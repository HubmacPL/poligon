// The vertex shader of a material on the mesh (DrawMesh, DrawModel), skinned (DrawSkinnedMesh)
// and instanced (DrawMeshInstances, Vegetation, ground cover) paths: one of
// POLIGON_VARIANT_VERTEX_MESH, _SKINNED, _INSTANCED is defined. The same shader serves every pass;
// the depth pass also works out where each vertex was in the previous frame (motion vectors),
// calling the material's Vertex a second time with the previous frame's context.
// Vertex inputs use TEXCOORDn semantics, n being the attribute's location. Private to the engine.
#include "poligon_internal/interpolants.hlsli"
#include "poligon_internal/vertex_resources.hlsli"

struct VertexInput {
    float3 position : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
#ifdef POLIGON_VARIANT_VERTEX_SKINNED
    uint4 joints : TEXCOORD3;
    float4 weights : TEXCOORD4;
    // Location 5, after joints and weights: Vulkan numbers inputs in the order they are
    // declared, Direct3D by the semantic, so both must agree with the pipeline.
    float2 uv1 : TEXCOORD5;  // the second set of texture coordinates (MeshVertex::uv1)
#ifdef MATERIAL_VERTEX_EXTRA
    float4 extra_color : TEXCOORD6;
    float4 extra_tangent : TEXCOORD7;
    float4 extra0 : TEXCOORD8;
    float4 extra1 : TEXCOORD9;
#endif
#else
    float2 uv1 : TEXCOORD3;  // the second set of texture coordinates (MeshVertex::uv1)
#ifdef MATERIAL_VERTEX_EXTRA
    float4 extra_color : TEXCOORD4;
    float4 extra_tangent : TEXCOORD5;
    float4 extra0 : TEXCOORD6;
    float4 extra1 : TEXCOORD7;
#endif
#endif
#ifdef POLIGON_VARIANT_VERTEX_INSTANCED
    uint instance : SV_InstanceID;
#endif
};

VertexState MakeVertexState(VertexInput input, float3 position, float3 normal) {
    VertexState state;
    state.object_position = position;
    state.object_normal = normal;
    state.uv0 = input.uv;
    state.uv1 = input.uv1;
#ifdef MATERIAL_VERTEX_EXTRA
    state.object_tangent = input.extra_tangent;
    state.color = input.extra_color;
    state.extra0 = input.extra0;
    state.extra1 = input.extra1;
#else
    state.object_tangent = float4(0.0, 0.0, 0.0, 0.0);
    state.color = float4(1.0, 1.0, 1.0, 1.0);
    state.extra0 = float4(0.0, 0.0, 0.0, 0.0);
    state.extra1 = float4(0.0, 0.0, 0.0, 0.0);
#endif
    state.world_offset = float3(0.0, 0.0, 0.0);
    state.varyings = (MaterialVaryings)0;
    return state;
}

float InstanceRandom(float3 foot) {
    float2 fixed_foot = foot.xz + noise_shift.xz;
    return frac(sin(dot(fixed_foot, float2(12.9898, 78.233))) * 43758.5453);
}

VertexContext MakeVertexContext(float4 frame_wind, float3 axis_x, float3 axis_y, float3 axis_z, float3 origin, float brightness,
                                float fade, bool previous) {
    VertexContext context;
    context.time = frame_wind.w;
    context.wind = frame_wind;
    context.wind_response = wind_response.xy;
    context.noise_shift = noise_shift.xyz;
    context.instance.foot = origin;
    context.instance.brightness = brightness;
    context.instance.fade = fade;
    context.instance.random = InstanceRandom(origin);
    context.axis_x = axis_x;
    context.axis_y = axis_y;
    context.axis_z = axis_z;
    context.origin = origin;
    if (previous) {
        context.draw = poligon_previous_draw;
    } else {
        context.draw = poligon_draw;
    }
    context.previous = previous;
    return context;
}

#ifdef POLIGON_VARIANT_VERTEX_INSTANCED
// A plant on trampled ground leans over, in a direction of its own, and gets lower.
float3 ApplyTrample(float3 world_position, float3 foot, float bend_response) {
    if (trample.w <= 0.0 || bend_response <= 0.0) {
        return world_position;  // no map, or something that does not bend (a stone, a stump)
    }
    float2 uv = (foot.xz - trample.xy) * trample.z;
    if (any(uv < 0.0) || any(uv > 1.0)) {
        return world_position;
    }
    float pressed = trample_texture.SampleLevel(trample_sampler, uv, 0.0) * 0.85;
    if (pressed <= 0.001) {
        return world_position;
    }
    float height = max(world_position.y - foot.y, 0.0);
    float angle = frac(sin(dot(foot.xz, float2(39.346, 11.135))) * 24634.6345) * 6.2832;
    float3 moved = world_position;
    moved.y = foot.y + height * (1.0 - pressed);
    moved.xz += float2(cos(angle), sin(angle)) * height * pressed * 0.8;
    return moved;
}
#endif

#ifdef POLIGON_VARIANT_VERTEX_SKINNED
// The vertex placed by the pose whose joint matrices start at `first_joint`: a blend of the
// positions and normals that each of its four joints would give it.
void Skin(VertexInput input, uint first_joint, out float3 position, out float3 normal) {
    position = float3(0.0, 0.0, 0.0);
    normal = float3(0.0, 0.0, 0.0);
    for (int i = 0; i < 4; ++i) {
        uint address = (first_joint + input.joints[i]) * 64;
        float3 column0 = asfloat(instance_matrices.Load3(address));
        float3 column1 = asfloat(instance_matrices.Load3(address + 16));
        float3 column2 = asfloat(instance_matrices.Load3(address + 32));
        float3 column3 = asfloat(instance_matrices.Load3(address + 48));
        float weight = input.weights[i];
        position += weight * (column0 * input.position.x + column1 * input.position.y + column2 * input.position.z + column3);
        normal += weight * (column0 * input.normal.x + column1 * input.normal.y + column2 * input.normal.z);
    }
}
#endif

MaterialInterpolants main(VertexInput input) {
    MaterialInterpolants output;
    output.uv = input.uv * uv_scale.xy;
    output.uv1 = input.uv1;
    output.motion_clip = 0.0;
    output.previous_clip = 0.0;
    output.world_tangent = float4(0.0, 0.0, 0.0, 0.0);

#if defined(POLIGON_VARIANT_VERTEX_INSTANCED)
    uint address = ((uint)uv_scale.z + input.instance) * 64;
    float4 column0 = asfloat(instance_matrices.Load4(address));
    float3 column1 = asfloat(instance_matrices.Load3(address + 16));
    float3 column2 = asfloat(instance_matrices.Load3(address + 32));
    float4 column3 = asfloat(instance_matrices.Load4(address + 48));
    float brightness = column0.w + 1.0;  // SetInstanceBrightness: stored as brightness - 1
    float3 foot = column3.xyz;
    VertexState state = MakeVertexState(input, input.position, input.normal);
#ifdef MATERIAL_HAS_VERTEX
    Vertex(state, MakeVertexContext(wind, column0.xyz, column1, column2, foot, brightness, column3.w, false));
#endif
    float3 still_position = column0.xyz * state.object_position.x + column1 * state.object_position.y +
                            column2 * state.object_position.z + column3.xyz;
    still_position = ApplyTrample(still_position, foot, wind_response.x);
    float3 world_position = ApplyWind(still_position, foot, input.position, wind, wind_response.xy, noise_shift.xyz);
#ifdef MATERIAL_HAS_VERTEX
    world_position += state.world_offset;
#endif
    output.clip_position = mul(view_projection, float4(world_position, 1.0));
    // The cofactor matrix (columns: cross products of the other two columns) is the inverse
    // transpose times the determinant, so after normalizing it gives normals square to the
    // surface under any scale, without storing a second matrix per instance.
    output.world_normal = cross(column1, column2) * state.object_normal.x + cross(column2, column0.xyz) * state.object_normal.y +
                          cross(column0.xyz, column1) * state.object_normal.z;
#ifdef MATERIAL_VERTEX_EXTRA
    output.world_tangent = float4(column0.xyz * state.object_tangent.x + column1 * state.object_tangent.y +
                                  column2 * state.object_tangent.z, state.object_tangent.w);
    output.color = float4(object_color.rgb * brightness, object_color.a) * state.color;
#else
    output.color = float4(object_color.rgb * brightness, object_color.a);
#endif
    output.world_position = world_position;
    output.clip_distance = dot(shadow_clip_plane.xyz, world_position) + shadow_clip_plane.w;
    output.fade = column3.w;
    output.instance = float2(brightness, InstanceRandom(foot));
    output.foot = foot;
    output.varyings = state.varyings;
    if (motion.x > 0.0) {
#ifdef MATERIAL_HAS_VERTEX
        VertexState previous_state = MakeVertexState(input, input.position, input.normal);
        Vertex(previous_state, MakeVertexContext(previous_wind, column0.xyz, column1, column2, foot, brightness, column3.w, true));
        float3 previous_still = column0.xyz * previous_state.object_position.x + column1 * previous_state.object_position.y +
                                column2 * previous_state.object_position.z + column3.xyz;
        previous_still = ApplyTrample(previous_still, foot, wind_response.x);
        float3 previous_position =
            ApplyWind(previous_still, foot, input.position, previous_wind, wind_response.xy, noise_shift.xyz) + previous_state.world_offset;
#else
        float3 previous_position = ApplyWind(still_position, foot, input.position, previous_wind, wind_response.xy, noise_shift.xyz);
#endif
        output.motion_clip = mul(motion_view_projection, float4(world_position, 1.0));
        output.previous_clip = mul(previous_view_projection, float4(previous_position, 1.0));
    }
#else
    float3 position = input.position;
    float3 normal = input.normal;
#ifdef POLIGON_VARIANT_VERTEX_SKINNED
    Skin(input, (uint)uv_scale.z, position, normal);
#endif
    float3 foot = float3(model._m03, model._m13, model._m23);
    VertexState state = MakeVertexState(input, position, normal);
#ifdef MATERIAL_HAS_VERTEX
    Vertex(state, MakeVertexContext(wind, model._m00_m10_m20, model._m01_m11_m21, model._m02_m12_m22, foot, 1.0, wind_response.z, false));
#endif
    float4 world_position = mul(model, float4(state.object_position, 1.0));
#ifndef POLIGON_VARIANT_VERTEX_SKINNED
    world_position.xyz = ApplyWind(world_position.xyz, foot, input.position, wind, wind_response.xy, noise_shift.xyz);
#endif
#ifdef MATERIAL_HAS_VERTEX
    world_position.xyz += state.world_offset;
#endif
    output.clip_position = mul(view_projection, world_position);
    output.world_normal = mul((float3x3)normal_matrix, state.object_normal);
#ifdef MATERIAL_VERTEX_EXTRA
    output.world_tangent = float4(mul((float3x3)model, state.object_tangent.xyz), state.object_tangent.w);
    output.color = object_color * state.color;
#else
    output.color = object_color;
#endif
    output.world_position = world_position.xyz;
    output.clip_distance = dot(shadow_clip_plane.xyz, world_position.xyz) + shadow_clip_plane.w;
    output.fade = wind_response.z;
    output.instance = float2(1.0, InstanceRandom(foot));
    output.foot = foot;
    output.varyings = state.varyings;
    if (motion.x > 0.0) {
        float3 previous_object = input.position;
        float3 previous_normal = input.normal;
#ifdef POLIGON_VARIANT_VERTEX_SKINNED
        Skin(input, (uint)uv_scale.w, previous_object, previous_normal);
#endif
        float3 previous_foot = float3(previous_model._m03, previous_model._m13, previous_model._m23);
#ifdef MATERIAL_HAS_VERTEX
        VertexState previous_state = MakeVertexState(input, previous_object, previous_normal);
        Vertex(previous_state, MakeVertexContext(previous_wind, previous_model._m00_m10_m20, previous_model._m01_m11_m21,
                                                 previous_model._m02_m12_m22, previous_foot, 1.0, wind_response.z, true));
        previous_object = previous_state.object_position;
#endif
        float4 previous_world = mul(previous_model, float4(previous_object, 1.0));
#ifndef POLIGON_VARIANT_VERTEX_SKINNED
        previous_world.xyz = ApplyWind(previous_world.xyz, previous_foot, input.position, previous_wind, wind_response.xy, noise_shift.xyz);
#endif
#ifdef MATERIAL_HAS_VERTEX
        previous_world.xyz += previous_state.world_offset;
#endif
        output.motion_clip = mul(motion_view_projection, world_position);
        output.previous_clip = mul(previous_view_projection, previous_world);
    }
#endif
    return output;
}

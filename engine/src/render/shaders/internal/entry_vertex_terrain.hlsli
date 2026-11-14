// The vertex shader of a material on the terrain path (Renderer::DrawTerrain), in every pass.
//
// The terrain is not one big mesh. One flat grid mesh (a square of 64 x 64 cells) is drawn
// many times, each copy stretched over a square piece of land ("patch"): small patches near
// the camera, large ones far away. This shader lifts every vertex to the height of the land
// at its place, read from an image that holds the whole height map, or for a streamed
// terrain one page of an array of them (one page per patch of the world, see
// Renderer::CreateTerrainPages). Then the material's Vertex may move it: the terrain's object
// space is the world relative to the camera (axes of unit length, origin at the camera).
//
// The grid mesh has a rim of extra vertices marked with position.y = -1. They are pushed
// down to form a "skirt" that hides the gaps where a small patch meets a large one.
// Private to the engine.
#include "poligon_internal/interpolants.hlsli"
#include "poligon_internal/vertex_resources.hlsli"

struct VertexInput {
    float3 position : TEXCOORD0;  // xz: 0..1 across the patch, y: -1 for skirt vertices
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    uint instance : SV_InstanceID;
};

VertexState MakeTerrainVertexState(float3 position, float2 point_position) {
    VertexState state;
    state.object_position = position;
    state.object_normal = float3(0.0, 1.0, 0.0);
    state.object_tangent = float4(0.0, 0.0, 0.0, 0.0);
    state.uv0 = point_position;
    state.uv1 = float2(0.0, 0.0);
    state.color = float4(1.0, 1.0, 1.0, 1.0);
    state.extra0 = float4(0.0, 0.0, 0.0, 0.0);
    state.extra1 = float4(0.0, 0.0, 0.0, 0.0);
    state.world_offset = float3(0.0, 0.0, 0.0);
    state.varyings = (MaterialVaryings)0;
    return state;
}

VertexContext MakeTerrainVertexContext(float4 frame_wind, bool previous) {
    VertexContext context;
    context.time = frame_wind.w;
    context.wind = frame_wind;
    context.wind_response = float2(0.0, 0.0);
    context.noise_shift = noise_shift.xyz;
    context.instance.foot = float3(0.0, 0.0, 0.0);
    context.instance.brightness = 1.0;
    context.instance.fade = 1.0;
    context.instance.random = 0.0;
    context.axis_x = float3(1.0, 0.0, 0.0);
    context.axis_y = float3(0.0, 1.0, 0.0);
    context.axis_z = float3(0.0, 0.0, 1.0);
    context.origin = float3(0.0, 0.0, 0.0);
    if (previous) {
        context.draw = poligon_previous_draw;
    } else {
        context.draw = poligon_draw;
    }
    context.previous = previous;
    return context;
}

MaterialInterpolants main(VertexInput input) {
    // One matrix per patch, read as plain bytes. Column 0 holds the patch's size (x) and the
    // index of the page's last point that holds land along x and z (yz), column 3 its corner;
    // column 1: x = its page, z = the page's height of image value 0, w = the page's height of
    // image value 1 above that; column 2: xy = world x and z of the page's first point. All
    // relative to the camera.
    uint address = ((uint)uv_scale.z + input.instance) * 64;
    float3 size_and_last = asfloat(instance_matrices.Load3(address));
    float patch_size = size_and_last.x;
    float4 page_heights = asfloat(instance_matrices.Load4(address + 16));
    float2 page_corner = asfloat(instance_matrices.Load2(address + 32));
    float3 patch_corner = asfloat(instance_matrices.Load3(address + 48));
    int page = (int)(page_heights.x + 0.5);

    // Where the vertex is on its page, in points; never beyond the page's edge.
    float2 point_position = (patch_corner.xz + input.position.xz * patch_size - page_corner) / terrain_map.z;
    point_position = clamp(point_position, float2(0.0, 0.0), min(terrain_map_heights.zw, size_and_last.yz));
    float height = terrain_height_texture.Load(int4(int2(point_position + 0.5), page, 0)) * page_heights.w + page_heights.z;
    if (input.position.y < -0.5) {
        // Skirts hang down only in the picture. Seen from the sun they are walls standing
        // on every patch edge, which would shadow the slope below them in a grid pattern.
        height -= (patch_size * 0.06 + 0.5) * terrain_map.w;
    }
    float3 ground = float3(page_corner.x + point_position.x * terrain_map.z, height, page_corner.y + point_position.y * terrain_map.z);

    MaterialInterpolants output;
    VertexState state = MakeTerrainVertexState(ground, point_position);
#ifdef MATERIAL_HAS_VERTEX
    Vertex(state, MakeTerrainVertexContext(wind, false));
#endif
    float3 world_position = state.object_position + state.world_offset;
    output.clip_position = mul(view_projection, float4(world_position, 1.0));
    // The fragment shader works out the real direction of the ground from the height image.
    output.world_normal = state.object_normal;
    output.color = object_color * state.color;
    output.uv = state.uv0;
    output.uv1 = state.uv1;
    output.world_tangent = float4(0.0, 0.0, 0.0, 0.0);
    output.world_position = world_position;
    output.clip_distance = 0.0;  // terrain always casts (Environment::shadow_focus_ahead)
    output.fade = 1.0;
    output.instance = float2(1.0, 0.0);
    output.foot = float3(0.0, 0.0, 0.0);
    output.terrain_page = float2((float)page, page_heights.w);
    output.varyings = state.varyings;
    // The ground stands still unless the material moves it: only the cameras differ.
    output.motion_clip = 0.0;
    output.previous_clip = 0.0;
    if (motion.x > 0.0) {
        float3 previous_position = world_position;
#ifdef MATERIAL_HAS_VERTEX
        VertexState previous_state = MakeTerrainVertexState(ground, point_position);
        Vertex(previous_state, MakeTerrainVertexContext(previous_wind, true));
        previous_position = previous_state.object_position + previous_state.world_offset;
#endif
        output.motion_clip = mul(motion_view_projection, float4(world_position, 1.0));
        output.previous_clip = mul(previous_view_projection, float4(previous_position, 1.0));
    }
    return output;
}

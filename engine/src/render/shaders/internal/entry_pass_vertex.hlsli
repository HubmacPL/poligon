// The vertex shader of a mesh render pass: the mesh's vertices (MeshVertex) and the call's
// instance transforms (the frame's storage buffer of float4x4, relative to the camera, column by column as
// glm keeps them), handed to the pass's PassVertex. Vertex inputs use TEXCOORDn semantics, n
// being the attribute's location, as the engine's mesh pipelines. Private to the engine.
struct PassMeshVertex {
    float3 position : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float2 uv1 : TEXCOORD3;
    uint instance : SV_InstanceID;
};

[[vk::binding(0, 0)]] ByteAddressBuffer pass_instances : register(t0, space0);

PassVaryings main(PassMeshVertex vertex) {
    PassVertexInput input;
    input.position = vertex.position;
    input.normal = vertex.normal;
    input.uv0 = vertex.uv;
    input.uv1 = vertex.uv1;
    input.instance = vertex.instance;
    // The call's instances start at pass_flags.y in the frame's buffer (SV_InstanceID counts
    // from 0 on Direct3D 12 whatever the first instance).
    uint base = (vertex.instance + (uint)pass_flags.y) * 64u;
    float4 c0 = asfloat(pass_instances.Load4(base));
    float4 c1 = asfloat(pass_instances.Load4(base + 16u));
    float4 c2 = asfloat(pass_instances.Load4(base + 32u));
    float4 c3 = asfloat(pass_instances.Load4(base + 48u));
    // Rows given as columns, transposed: mul(transform, p) is c0 * x + c1 * y + c2 * z + c3 * w.
    input.transform = transpose(float4x4(c0, c1, c2, c3));
    return PassVertex(input);
}

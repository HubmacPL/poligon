// How a surface reflects light: GGX with the diffuse part, and the split-sum environment term.
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_BRDF_HLSLI
#define POLIGON_BRDF_HLSLI

static const float kPi = 3.14159265;

// The split-sum environment BRDF as two numbers (scale and bias of the specular color),
// fitted in closed form instead of read from a table (Karis, "Physically Based Shading on
// Mobile", 2014, after Lazarov 2013).
float2 EnvironmentBrdf(float roughness, float n_dot_v) {
    const float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
    const float4 c1 = float4(1.0, 0.0425, 1.04, -0.04);
    float4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * n_dot_v)) * r.x + r.y;
    return float2(-1.04, 1.04) * a004 + r.zw;
}

// The parts of SurfaceReflection: the Fresnel term, the GGX highlight scaled by pi (both
// before n_dot_l) and n_dot_l itself.
void SurfaceReflectionTerms(float3 normal, float3 to_camera, float3 to_light, float3 specular_color, float roughness, float n_dot_v,
                            out float3 fresnel, out float3 highlight, out float n_dot_l) {
    n_dot_l = saturate(dot(normal, to_light));
    float3 half_vector = normalize(to_light + to_camera);
    float n_dot_h = saturate(dot(normal, half_vector));
    float v_dot_h = saturate(dot(to_camera, half_vector));
    float a = roughness * roughness;
    float a2 = a * a;
    float denominator = n_dot_h * n_dot_h * (a2 - 1.0) + 1.0;
    float distribution = a2 / (kPi * denominator * denominator);
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    float geometry = (n_dot_l / (n_dot_l * (1.0 - k) + k)) * (n_dot_v / (n_dot_v * (1.0 - k) + k));
    float edge = 1.0 - v_dot_h;
    float edge2 = edge * edge;
    fresnel = specular_color + (1.0 - specular_color) * (edge2 * edge2 * edge);
    float3 specular = distribution * geometry * fresnel / max(4.0 * n_dot_l * n_dot_v, 0.0001);
    highlight = specular * kPi;
}

// What a surface sends towards the camera of light arriving from `to_light`: a GGX highlight
// and the diffuse part. Light units are chosen so that a white, rough surface facing a light
// reflects exactly the light's color; the highlight is scaled by pi to match.
float3 SurfaceReflection(float3 normal, float3 to_camera, float3 to_light, float3 diffuse_color, float3 specular_color,
                         float roughness, float n_dot_v) {
    float3 fresnel;
    float3 highlight;
    float n_dot_l;
    SurfaceReflectionTerms(normal, to_camera, to_light, specular_color, roughness, n_dot_v, fresnel, highlight, n_dot_l);
    return (diffuse_color * (1.0 - fresnel) + highlight) * n_dot_l;
}

// SurfaceReflection under a light whose highlight has its own color: `diffuse_light` lights the
// diffuse part, `highlight_light` the highlight. With the two equal it is SurfaceReflection
// times that light (the highlight's term below is then zero).
float3 SurfaceReflectionTwoColors(float3 normal, float3 to_camera, float3 to_light, float3 diffuse_color, float3 specular_color,
                                  float roughness, float n_dot_v, float3 diffuse_light, float3 highlight_light) {
    float3 fresnel;
    float3 highlight;
    float n_dot_l;
    SurfaceReflectionTerms(normal, to_camera, to_light, specular_color, roughness, n_dot_v, fresnel, highlight, n_dot_l);
    float3 reflected = (diffuse_color * (1.0 - fresnel) + highlight) * n_dot_l;
    // With one color the operations of SurfaceReflection times the light, so that a light without
    // a highlight color of its own gives (nearly: the compiler may order them otherwise) the
    // pixels it gave before there was one.
    [branch] if (all(highlight_light == diffuse_light)) {
        return reflected * diffuse_light;
    }
    return reflected * diffuse_light + highlight * n_dot_l * (highlight_light - diffuse_light);
}

#endif  // POLIGON_BRDF_HLSLI

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "poligon/core/color.h"
#include "poligon/core/graphics_backend.h"
#include "poligon/core/image.h"
#include "poligon/core/math.h"
#include "poligon/render/overlay.h"
#include "poligon/render/particles.h"
#include "poligon/render/shader_package.h"

namespace poligon {

// How the wide range of scene brightness is squeezed into what a display can show.
enum class ToneMapping {
    None,  // values are used as they are and clipped at white; exact, for tests
    Aces,  // filmic curve: bright areas roll off smoothly instead of clipping
    // AgX (Troy Sobotka's transform, as in Blender and Godot): very bright colors bleach
    // towards white keeping their hue, where ACES turns them yellow, cyan or magenta.
    AgX,
    AgXPunchy,  // AgX with its "Punchy" look: more contrast and saturation
};


// A picture of one stage of the frame instead of the finished frame, for finding out which
// stage is responsible for something that looks wrong.
enum class DebugView {
    None,              // the finished frame
    AmbientOcclusion,  // white = open, dark = occluded
    Fog,               // the light added by volumetric fog
    Bloom,             // the blurred image that bloom mixes in
    CloudShadow,       // the cloud shadow image seen from above (north up, the camera in the middle): white = sunlit
    Motion,            // motion vectors (with TAA): gray-yellow = still, red and green = moved, blue = worked out from depth
    // What a material's Light gets on lit meshes and impostors, as color, without lighting or
    // tone mapping (the rest of the frame is drawn as usual), to compare a plant's mesh with its
    // impostor (docs/en/shaders.md, Impostors):
    LightNormal,  // the normal: 0.5 + 0.5 * normal per axis (world)
    LightSpread,  // how far the normals under the pixel agree (ImpostorNormalLength): white = all, darker = spread
    LightCustom,  // red, green: MaterialCustom's first two values as the impostor keeps them; blue: the share of
                  // the pixel the material's own parts made (1 on a mesh with MaterialCustom, else 0)
    LightShadow,  // red: the sun's shadow (1 = lit); green: direct occlusion; blue: translucent
};

// A color lookup table on the graphics card (Renderer::CreateColorLut).
struct ColorLutHandle {
    std::uint32_t id = 0;
};

// What happens to the picture after the scene is drawn. Starts as RendererConfig::post and
// can be changed at any time with Renderer::SetPostSettings.
struct PostSettings {
    ToneMapping tone_mapping = ToneMapping::Aces;
    // Brightness multiplier applied before tone mapping.
    float exposure = 1.0f;

    // Bloom: bright areas spread a soft glow over their surroundings, as in a camera lens.
    // bloom_strength is the share of the blurred image in the final one.
    bool bloom = false;
    float bloom_strength = 0.05f;

    // Automatic exposure: brightness is adjusted so that the average of the image comes out
    // at auto_exposure_target, the way an eye adapts. `exposure` still multiplies the result.
    // The multiplier stays between auto_exposure_min and auto_exposure_max. Adaptation runs
    // in time, not in frames (Environment::frame_seconds): after one time constant the eye
    // has covered 63% of the way to the new brightness, after three 95%. Like an eye, it
    // adapts faster when the scene gets brighter (auto_exposure_brighter_seconds) than when
    // it gets darker (auto_exposure_darker_seconds). The first frame goes all the way.
    bool auto_exposure = false;
    float auto_exposure_target = 0.25f;
    float auto_exposure_min = 0.05f;
    float auto_exposure_max = 8.0f;
    float auto_exposure_brighter_seconds = 0.5f;
    float auto_exposure_darker_seconds = 2.0f;

    DebugView debug_view = DebugView::None;

    // Temporal anti-aliasing (TAA): the camera shifts by a different fraction of a pixel
    // every frame and each frame is blended into the result of the previous ones, which
    // smooths edges, thin leaves, shimmering highlights and dithered fades. The first frame
    // after turning it on, after ResetTemporalHistory and after a camera jump of more than
    // 25 m has no history and is shown as rendered. Off by default, so that a single frame
    // (tests, examples) looks the same however many frames came before.
    bool temporal_aa = false;
    // Share of the new frame in each blend: smaller is smoother and more stable, larger
    // reacts faster to change. 0.1 means about the last ten frames count.
    float temporal_aa_blend = 0.1f;
    // Undoes some of the softness of TAA: 0 = none, 0.5 = moderate.
    float sharpen = 0.0f;
    // Contrast adaptive sharpening after tone mapping (AMD's FidelityFX CAS): sharpens more where
    // the local contrast is low and less at strong edges, so it gives back the fine texture TAA
    // softens without the rings of `sharpen`. adaptive_sharpness 0 to 1 is CAS's own knob (0
    // still sharpens, with the least ringing). Off by default. See rendering.md.
    bool adaptive_sharpening = false;
    float adaptive_sharpness = 0.5f;

    // Color grading, applied around tone mapping. temperature: -1 cold (blue) to 1 warm
    // (orange); tint: -1 green to 1 magenta; saturation: 0 gray, 1 unchanged, above 1
    // stronger; contrast: 1 unchanged, around middle gray; vignette: how much the corners
    // darken (0 = none, 0.3 = noticeable).
    float temperature = 0.0f;
    float tint = 0.0f;
    float saturation = 1.0f;
    float contrast = 1.0f;
    float vignette = 0.0f;

    // A color lookup table (poligon/render/color_lut.h), applied after the tone curve and
    // contrast, before the vignette: the look a color grading tool exported as a ".cube" file.
    // It works on sRGB-encoded values, as such tools do. `lut` is one made with
    // Renderer::CreateColorLut; when it is 0, `lut_file` names a ".cube" file the renderer
    // reads itself the first time it sees that name (a path as given: relative to the working
    // directory), as the settings file gives it ("post.lut FILE", "none" for no table). A file
    // that cannot be read is reported on the error output and no table is applied.
    ColorLutHandle lut;
    std::string lut_file;
};

// How the window is shown (Renderer::SetWindowMode).
enum class WindowMode {
    Windowed,
    // Exclusive fullscreen: the display switches to the asked resolution and only the game
    // is shown, as in most games; not a borderless window over the desktop.
    Fullscreen,
};

struct RendererConfig {
    int width = 1280;
    int height = 720;
    // true: no window is created; frames are rendered to an off-screen image only.
    bool headless = false;
    GraphicsBackend backend = GraphicsBackend::Default;
    // Turns on the graphics API's debug layer when it is installed. Slower; for verification runs.
    bool enable_validation = false;
    const char* window_title = "Poligon";
    // Background color where no sky is drawn. Fixed for the lifetime of the renderer,
    // because Direct3D 12 wants to know the clear color when the image is created.
    Color clear_color{0.0f, 0.0f, 0.0f, 1.0f};
    // Multisample anti-aliasing: each pixel is covered by this many samples, which smooths
    // edges. 1 (off), 2, 4 or 8. Falls back to fewer if the card does not support the count.
    int msaa_samples = 4;
    // Width and height in pixels of each of the four shadow images (cascades).
    int shadow_map_size = 2048;
    // Share of the drawn width and height of the cloud image (Environment::clouds); the clouds
    // are walked at this size and stretched over the sky.
    float cloud_resolution = 0.25f;
    // The two far cascades use only this share of their image's width and height: they
    // cover large areas where fine shadow detail is lost anyway, and in a forest their cost
    // grows with every pixel (crowns overlap many times as seen from the sun).
    float far_shadow_scale = 1.0f;
    // The scene is drawn at this share of the width and height and brought back to full
    // size by temporal anti-aliasing, which fills in the detail over several frames ("TAA
    // upscaling"). 1 = full resolution. Used only when multisampling is off; while TAA is
    // off the smaller picture is simply stretched.
    float render_scale = 1.0f;
    // Tone mapping, exposure and bloom; see PostSettings.
    PostSettings post;
    // Debug windows drawn over the picture with Dear ImGui (see poligon/debug/debug_ui.h).
    // Ignored in headless mode: without a window there is nobody to look at them.
    bool debug_ui = false;
};

// Where the picture is taken from: world positions in double (see poligon/core/math.h). The
// renderer draws everything relative to `position` (subtracted in double on the processor),
// so a camera tens of kilometers from the origin sees as sharp a picture as one at it.
struct Camera {
    glm::dvec3 position{0.0, 2.0, 5.0};
    glm::dvec3 target{0.0, 0.0, 0.0};
    glm::vec3 up{0.0f, 1.0f, 0.0f};
    float vertical_fov_degrees = 60.0f;
    float near_plane = 0.1f;
    float far_plane = 1000.0f;
};

// The sun: light arriving everywhere from one direction, plus plain ambient light.
struct DirectionalLight {
    // Direction the light travels (from the light towards the scene).
    glm::vec3 direction{-0.4f, -1.0f, -0.3f};
    Color color{1.0f, 1.0f, 1.0f, 1.0f};
    // Light that reaches every surface regardless of direction. With Environment::sky_light
    // this is replaced by light from the sky and the ground.
    Color ambient{0.15f, 0.15f, 0.15f, 1.0f};
    // The color of the sun's highlights (the specular part of its light on every lit surface,
    // impostors and the sun's glint on water), when use_specular_color is true; otherwise
    // highlights take `color`. Lets a game give its sun a highlight brighter or warmer than its
    // light on matte surfaces, as older games did. Not the light of fog or clouds.
    bool use_specular_color = false;
    Color specular_color{1.0f, 1.0f, 1.0f, 1.0f};
};

// How the sky's colors are found (Environment::sky_model).
enum class SkyModel {
    // Three colors given by hand: sky_zenith, sky_horizon, sky_ground.
    Simple,
    // From a model of the atmosphere (poligon/render/sky.h): the sky drawn from scattering
    // in the air, the sun's light reddened and dimmed by the air in front of it, and the
    // three colors worked out from the same model (they then replace the given ones for the
    // sky light, clouds, fog and haze).
    Atmosphere,
};

// Everything around the scene: sky, the light it gives, shadows and fog. The default
// (no sky, no fog, shadows on) keeps a scene looking as plain as possible.
struct Environment {
    // Draw the sky as the background instead of the clear color.
    bool draw_sky = false;
    SkyModel sky_model = SkyModel::Simple;
    Color sky_zenith{0.16f, 0.32f, 0.75f, 1.0f};   // straight up
    Color sky_horizon{0.60f, 0.72f, 0.88f, 1.0f};  // at eye level
    Color sky_ground{0.20f, 0.18f, 0.15f, 1.0f};   // below the horizon
    // With SkyModel::Atmosphere and time_of_day at 0 or above: the sun stands where it does
    // at that hour of local solar time (12 = noon) on day_of_year at `latitude` degrees north
    // (ComputeSunDirection), instead of along DirectionalLight::direction. The light's color
    // is then the sun's color above the air. The default place is Batorz, near Lublin.
    float time_of_day = -1.0f;
    float day_of_year = 172.0f;
    float latitude = 50.86f;
    // The air of the atmosphere model (SkyModel::Atmosphere; see AtmosphereSettings in
    // sky.h): Rayleigh scattering's amount, the aerosols' amount (Mie scattering; clean air
    // over the sea below 1, haze above) and the height over which they thin out, meters.
    // The defaults give Hillaire's Earth. Changing them rebuilds the model's tables once.
    float rayleigh_scale = 1.0f;
    float aerosol_density = 1.0f;
    float aerosol_height = 1200.0f;

    // Light surfaces from the sky colors (upward-facing ones from the zenith, downward-facing
    // ones from the ground) instead of DirectionalLight::ambient, and let smooth surfaces
    // mirror the sky.
    bool sky_light = false;

    // Leave out of the picture instances, meshes and impostors that the scene's depth of two
    // frames before, moved onto this frame's camera, wholly hides (not out of shadows; never
    // terrain). Off by default. See rendering.md, "Occlusion culling by depth".
    bool occlusion_culling = false;
    float sky_light_intensity = 1.0f;

    // The drawn sky's own brightness, apart from the scene's. 0 (the default): the sky is
    // exposed with the scene, like everything else. Above 0: the drawn sky with the sun's
    // disc, the clouds over it, and the sky and clouds that water mirrors reach the screen at
    // this brightness whatever the scene's exposure (PostSettings::exposure and automatic
    // exposure): 1 shows them as an exposure of 1 would. So a game can keep a dark scene under
    // a bright sky. The tone curve and color grading still apply to them. It does not change
    // the sky's light on the scene (sky_light, the sky light map: ambient light and
    // reflections on other surfaces), fog and haze in front of the sky, or the sun's highlight
    // on water; and sky_light_intensity then brightens only that light, not the drawn sky or
    // the clouds. With automatic exposure the exposure then follows one frame behind (the sky
    // is drawn before the frame is measured), and the first frame is not adapted yet.
    float sky_brightness = 0.0f;
    // With sky_brightness above 0: the sun that lights the drawn sky and the clouds (and their
    // mirror image in water), in place of DirectionalLight::color, so that a game can light
    // its scene with a sun of its own color and strength and keep the sky and clouds as the
    // sky model gives them. With SkyModel::Atmosphere it is the sun's color above the air
    // (the model reddens and dims it for the clouds, by the time of day); with
    // SkyModel::Simple the color of the sun's disc and of the clouds' sunlight (the sky's
    // colors are the given ones). Black (the default): the scene's sun.
    Color sky_sun{0.0f, 0.0f, 0.0f, 1.0f};
    // Multiplies the light of the drawn clouds and of their mirror image in water, on top of
    // sky_brightness and sky_sun: above 1 clouds brighter than the sky around them, below 1
    // darker. Not their shadows, nor the sky light the scene gets from them.
    float cloud_brightness = 1.0f;

    // The sun casts shadows up to this distance from the camera (meters). Shadows are skipped
    // when the sun's color is black (and its specular_color, if it has one).
    bool shadows = true;
    float shadow_distance = 120.0f;
    // 0 to 1: how much the sun's shadows are focused on what lies ahead of the camera. 0 (the
    // default): everything that can cast a shadow into the picture does, also from behind the
    // camera. Above 0: what of meshes, plants and ground cover lies farther behind the camera
    // than (1 - shadow_focus_ahead) of a cascade's radius, along the view's direction on the
    // ground, casts no shadow in that cascade (cut off pixel by pixel, so a tree's shadow
    // shortens smoothly as the camera turns), so trees at the player's back no longer shade
    // the ground in front when the sun is behind. The cascades themselves do not move; terrain,
    // spot lights and the clouds' shadow are not affected. 0.6 is about what older games did by
    // moving their shadow map ahead of the camera. Can change every frame.
    float shadow_focus_ahead = 0.0f;
    // With shadow_focus_ahead above 0: casters are cut off at the plane pixel by pixel, and the
    // shadow of what lies just past it fades in over this many meters (0 = a hard cut), so a
    // shadow neither jumps nor ends in a line as the camera turns.
    float shadow_focus_fade = 3.0f;

    // Fog: 0 turns it off; 0.01 hides things about 300 m away. Distant objects fade into fog_color.
    float fog_density = 0.0f;
    Color fog_color{0.60f, 0.72f, 0.88f, 1.0f};

    // Volumetric fog: the fog is computed along the line of sight of every pixel instead of
    // from the distance alone. Fog in the sun's shadow is darker, so shafts of light show
    // between trees; the fog glows around the sun; it can thin out with height; it also
    // covers the sky. Uses fog_density and fog_color.
    bool volumetric_fog = false;
    // The fog is at full density up to fog_base_height (meters) and above it thins out by
    // this factor per meter: 0 = same everywhere, 0.1 = a layer about 10 m thick.
    float fog_height_falloff = 0.0f;
    float fog_base_height = 0.0f;
    // Brightness of fog in shadow relative to sunlit fog. Lower = stronger shafts.
    float fog_shadow_brightness = 0.35f;
    // Strength of the glow around the sun. 0 turns it off.
    float fog_sun_glow = 1.0f;
    // 0 to 1: how much fog (volumetric or simple) and the haze of distance take the color of
    // the sky in the direction one looks, from the sky light map (with sky_light), instead of
    // fog_color and the horizon's color: at 1 the fog matches the sky behind it, clouds included.
    float fog_sky_color = 0.0f;
    // Steps along each line of sight of volumetric fog, and the quality of ambient occlusion as
    // samples per pixel: up to 8 is XeGTAO's low level, 12 medium, 20 high, more ultra. More is
    // smoother and costs more (set by GraphicsQuality).
    int fog_steps = 32;
    int ambient_occlusion_samples = 20;
    // Water mirrors what is on screen by walking each reflected ray this many steps through
    // the depth image, up to water_reflection_distance meters; 0 mirrors only the sky.
    int water_reflection_steps = 24;
    float water_reflection_distance = 400.0f;

    // Volumetric clouds in a layer of the sky, with their shadows on the land (drawn where
    // the sky shows, so only with draw_sky). Coverage: 0 = clear, 1 = overcast (it moves a
    // threshold on the clouds' shape, so it is not the share of sky or land covered); they also
    // turn the sky's light greyer and softer. Heights in meters; density is the light lost
    // per meter inside a cloud. They drift downwind (wind_direction, wind_time) at
    // cloud_speed meters per second. Steps along each line of sight and towards the sun:
    // more is smoother and costs more (set by GraphicsQuality).
    bool clouds = false;
    float cloud_coverage = 0.45f;
    float cloud_bottom = 1500.0f;
    float cloud_top = 3500.0f;
    float cloud_density = 0.02f;
    float cloud_size = 6000.0f;     // meters across one repeat of the cloud shapes
    float cloud_speed = 8.0f;
    // How much the weather map varies the coverage across the land: 0 = the same everywhere
    // (scattered clouds of one kind), 1 = large clear areas and large overcast ones, several
    // kilometers across. Fair-weather cumulus is about 0.4.
    float cloud_variation = 0.9f;
    bool cloud_shadows = true;
    int cloud_steps = 48;
    int cloud_light_steps = 5;

    // Haze of distance (aerial perspective): far things fade into a haze that is bluish away
    // from the sun and bright towards it. Density per meter; 0 = off. Its color is the sky's
    // horizon color.
    float aerial_density = 0.0f;
    // How much sunlight thin leaves (double-sided materials) let through to their far side.
    float foliage_translucency = 0.35f;

    // Wind: the direction it blows towards (world x and z), its strength (1 = a moderate
    // breeze; 0 turns the wind off) and how long it has been blowing, in seconds. Give the
    // game's own time, not the clock, so that replays match. Plants move according to
    // their materials (Material::wind_bend, wind_flutter); shadows move with them.
    glm::vec2 wind_direction{1.0f, 0.0f};
    float wind_strength = 0.0f;
    float wind_time = 0.0f;

    // Game time since the previous frame, in seconds: what automatic exposure adapts over.
    // Give the time the frame's ticks covered (ticks / ticks per second), not the clock, so
    // that replays match; 0 (no tick since the last frame) leaves the exposure where it is.
    float frame_seconds = 1.0f / 60.0f;

    // Multiplies the distances of every MeshLodGroup drawn this frame (DrawMesh and
    // DrawSkinnedMesh with levels of detail): above 1 objects keep their detailed levels
    // farther away. Set from GraphicsQuality::mesh_detail by ApplyGraphicsQuality.
    float mesh_detail = 1.0f;

    // Ambient occlusion: crevices and places close to other surfaces (the inside of a tree
    // crown, where a trunk meets the ground) receive less ambient light. Computed from what
    // is on screen. Does not affect direct sunlight.
    bool ambient_occlusion = false;
    // How far (meters) a surface can be to still darken another.
    float ambient_occlusion_radius = 0.6f;
    // 0 to 1: how much of the darkening is applied (1 = as XeGTAO gives it).
    float ambient_occlusion_strength = 1.0f;

    // Debug aid: tints surfaces by the shadow cascade that shades them (red, green, blue,
    // yellow from near to far).
    bool show_shadow_cascades = false;
    // Shadows soften with distance from what casts them, as under a real sun: sharp at a
    // trunk's foot, soft under a crown. The sun's apparent size in degrees (the real one is
    // 0.53; a hazy sky spreads it); 0 = every shadow edge as soft as the fixed filter.
    // soft_shadows turns it off (GraphicsQuality::soft_shadows).
    float sun_angular_size = 0.0f;
    bool soft_shadows = true;

    // The pictures of the land's color (TerrainMaterial::color_map) on every terrain: shown at all, how
    // far their blend lies (their near and far distances times this) and how much they tint the near
    // ground layers (their tint times this, at most 1).
    bool terrain_color_map = true;
    float terrain_color_distance_scale = 1.0f;
    float terrain_color_tint_scale = 1.0f;
};

// How a view model is drawn (Renderer::BeginViewModel): the hands and the weapon of a first-person
// player, which must not sink into a tree the player stands at, nor be cut by the near plane, nor
// stretch when the camera zooms through a scope.
struct ViewModel {
    // Its own angle of view, independent of the camera's.
    float vertical_fov_degrees = 65.0f;
    // Its own near and far planes, meters from the camera.
    float near_plane = 0.01f;
    float far_plane = 4.0f;
};

struct MeshVertex {
    glm::vec3 position;
    glm::vec3 normal;
    // Texture coordinates: (0, 0) is the top-left corner of the image, (1, 1) the bottom-right.
    glm::vec2 uv;
    // A second set (glTF TEXCOORD_1), for occlusion maps; meshes without one repeat `uv`.
    glm::vec2 uv1;
};

// Which joints of a skeleton a vertex follows, and how strongly. One per vertex of a
// skinned mesh, next to its MeshVertex. Weights add up to 1; unused slots have weight 0.
// See poligon/animation/animation.h.
struct SkinVertex {
    std::uint8_t joints[4] = {0, 0, 0, 0};
    float weights[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};

// The extra vertex stream (docs/en/shaders.md): what a material shader with
// MATERIAL_VERTEX_EXTRA reads per vertex besides MeshVertex, in a second buffer, so that meshes
// of other materials do not carry it. From glTF: COLOR_0, TANGENT, TEXCOORD_2 (data0.xy) and
// TEXCOORD_3 (data0.zw); data1 is for code.
struct MeshVertexExtra {
    glm::vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    glm::vec4 tangent{0.0f, 0.0f, 0.0f, 0.0f};  // xyz: direction, w: the bitangent's sign (0: none)
    glm::vec4 data0{0.0f};
    glm::vec4 data1{0.0f};
};

// Identifies a mesh created by Renderer. An id of 0 is never a valid mesh.
struct MeshHandle {
    std::uint32_t id = 0;
};

// Identifies a material shader made by Renderer::CreateMaterialShader. An id of 0 is the
// engine's standard material. `package` is what the shader declares (its parameters, draw
// data and textures by name), kept by the renderer until DestroyMaterialShader.
struct MaterialShaderHandle {
    std::uint32_t id = 0;
    const ShaderPackage* package = nullptr;
};
// The limits of a material shader (docs/en/shaders.md, Limits).
inline constexpr int kMaxMaterialTextures = 8;
inline constexpr int kMaxMaterialVertexTextures = 4;
inline constexpr int kMaterialParameterBytes = 256;
inline constexpr int kMaterialDrawDataBytes = 512;

struct CompressedImage;  // poligon/core/texture_compression.h
enum class TextureFormat;  // poligon/core/texture_compression.h
struct ColorLut;         // poligon/render/color_lut.h

// A square grid of bytes laid over the ground (world x and z), as the renderer reads it for
// trampled plants (Renderer::SetTrampleMap) and sky occlusion (Renderer::SetSkyOcclusion).
struct GroundMap {
    const std::uint8_t* values = nullptr;  // resolution x resolution, row by row from `corner`
    int resolution = 0;
    glm::dvec2 corner{0.0};  // world x and z of the grid's outer corner with the smallest x and z
    float size = 0.0f;       // meters from edge to edge
    std::uint32_t version = 0;  // changes whenever the values change; the renderer copies them only then
};

// Gives the renderer a GroundMap at the start of every frame. TrampleMap (poligon/world/trample.h)
// and SkyOcclusionMap (poligon/world/sky_occlusion.h) are such sources, so the renderer needs to
// know nothing of how they are made.
class GroundMapSource {
public:
    virtual ~GroundMapSource() = default;
    virtual GroundMap GetGroundMap() const = 0;
};

// Identifies a texture created by Renderer. An id of 0 means "no texture".
struct TextureHandle {
    std::uint32_t id = 0;
};

struct TextureOptions {
    // true for images that hold colors: the bytes are sRGB-encoded and are converted to linear
    // values when sampled. false for images that hold other data (normal maps, roughness).
    bool is_color = true;
    // Mipmaps are smaller copies of the texture used when it is drawn small or far away;
    // without them distant textures shimmer.
    bool generate_mipmaps = true;
    // For the color texture of a cut-out material: its alpha cutoff. Each mipmap then has its
    // alpha scaled so that the same share of pixels stays above the cutoff as in the full
    // image; otherwise leaves thin out with distance and vanish from coarse shadow cascades.
    // 0 = off.
    float coverage_cutoff = 0.0f;
};

// At most this many point and spot lights light a frame (the nearest to the camera); at most
// kMaxShadowedSpotLights spot lights cast shadows.
inline constexpr int kMaxLights = 64;
inline constexpr int kMaxShadowedSpotLights = 4;

// A light shining from a point in every direction: a lamp, a campfire, a lantern
// (Renderer::DrawLight). It lights every surface the sun lights, particles lit the simple way,
// and the volumetric fog (the four lights nearest the camera); it casts no shadow.
struct PointLight {
    glm::dvec3 position{0.0};
    Color color{1.0f, 1.0f, 1.0f, 1.0f};
    // How bright: a white matte surface facing the light from 1 m away shows color times
    // intensity, as one facing a sun of that color would; the light falls with the square of
    // the distance.
    float intensity = 1.0f;
    // No light beyond this distance (meters); it fades smoothly to nothing before it.
    float range = 10.0f;
};

// A light from a point within a cone: a flashlight, a headlamp, a car's lamp.
struct SpotLight {
    glm::dvec3 position{0.0};
    glm::vec3 direction{0.0f, -1.0f, 0.0f};  // the cone's axis
    Color color{1.0f, 1.0f, 1.0f, 1.0f};
    float intensity = 1.0f;  // as PointLight::intensity, along the axis
    float range = 20.0f;
    // Angles from the axis, in degrees: full light within the inner one, none beyond the outer.
    float inner_angle_degrees = 15.0f;
    float outer_angle_degrees = 25.0f;
    // Cast shadows (from meshes, not from terrain or impostors), for the first
    // kMaxShadowedSpotLights such lights of a frame by distance from the camera.
    bool shadows = false;
};

// Identifies a render target (Renderer::CreateRenderTarget). An id of 0 means "the window"
// (or, headless, the renderer's own picture).
struct RenderTargetHandle {
    std::uint32_t id = 0;
};

// How a material covers what lies behind it (Material::blend), as glTF's alpha modes.
enum class BlendMode {
    // Solid; alpha is ignored (unless alpha_cutoff is set, which cuts as Cutout does).
    Opaque,
    // Pixels whose alpha is below alpha_cutoff (0.5 when it is 0) are not drawn: leaves, fences.
    Cutout,
    // See-through by its alpha: glass, a window, a bottle. Drawn after everything solid and
    // water, from the farthest object to the nearest, lit like any surface, with fog, writing
    // no depth. Casts no shadow and no ambient occlusion. See rendering.md.
    Blend,
};

// A material shader's values in a Material: its MaterialParameters and MaterialDrawData as the
// shader reads them, and its textures by slot. `parameters_set` has a bit for every 4 bytes of
// the parameters the Material set itself (SetParameter, SetParameterWords); the others follow
// the shader's current values (Renderer::SetMaterialShaderParameter).
struct MaterialShaderValues {
    std::array<std::uint8_t, kMaterialParameterBytes> parameters{};
    std::uint64_t parameters_set = 0;
    std::array<TextureHandle, kMaxMaterialTextures> textures{};
    std::array<TextureHandle, kMaxMaterialVertexTextures> vertex_textures{};
    std::array<std::uint8_t, kMaterialDrawDataBytes> draw_data{};
};


// How a surface looks. This is the metallic-roughness material model of glTF.
struct Material {
    // Base color; multiplied by `texture` when there is one.
    Color color{1.0f, 1.0f, 1.0f, 1.0f};
    TextureHandle texture;
    // Multiplies the mesh's texture coordinates; (4, 4) repeats the textures four times in each direction.
    glm::vec2 uv_scale{1.0f, 1.0f};
    // Pixels whose alpha (texture alpha times color alpha) is below this value are not drawn.
    // 0 turns it off. This is how leaves are drawn: a flat square with a picture of a twig,
    // of which only the twig is visible. A typical value is 0.5.
    float alpha_cutoff = 0.0f;
    // Solid, cut out by alpha, or blended (see BlendMode). Blend: the color's alpha times the
    // texture's alpha is how much of the surface's own color covers the background.
    BlendMode blend = BlendMode::Opaque;
    // Draw both sides of every triangle. Needed for thin things seen from both sides, such
    // as leaves; such surfaces also let some sunlight shine through.
    bool double_sided = false;
    // For double_sided: light the back side with the same normal as the front instead of the
    // opposite one. For grass blades, whose normals point mostly up so that a blade is lit
    // like the ground it grows from; flipped, half the blades would face the soil and go dark.
    bool back_faces_keep_normal = false;
    // False: left out of the depth image that ambient occlusion is computed from (and added
    // to it right after). For grass: the screen-space method takes a thin blade for a solid
    // wall and would blacken both the blade and the ground around it.
    bool casts_ambient_occlusion = true;
    // 0 to 1: how far the normal is turned towards straight up before lighting, on both
    // sides. Grass at 1 is lit like the flat ground it stands on, whichever way its cards
    // or blades face; low plants such as ferns look right at about 0.5.
    float normal_up = 0.0f;

    // 0 = non-metal (wood, stone, leaves), 1 = bare metal.
    float metallic = 0.0f;
    // 0 = mirror-smooth, 1 = completely matte.
    float roughness = 0.8f;
    // Normal map: per-pixel surface direction that adds fine relief without more triangles.
    // Create it with TextureOptions::is_color = false.
    TextureHandle normal_texture;
    // Combined data texture, glTF layout: green = roughness, blue = metallic, both multiplied
    // by the factors above; red = ambient occlusion (how much a crevice is shielded from
    // ambient light), used when occlusion_in_orm is true. Create it with is_color = false.
    TextureHandle orm_texture;
    bool occlusion_in_orm = false;
    // Ambient occlusion in its own image (glTF occlusionTexture), red channel, read with the
    // texture coordinates `occlusion_uv_set` (0 = MeshVertex::uv, scaled by uv_scale; 1 = uv1,
    // as is). Multiplies the occlusion from orm_texture. Create it with is_color = false.
    TextureHandle occlusion_texture;
    int occlusion_uv_set = 0;
    // How much of that occlusion (orm_texture red and occlusion_texture together) also darkens
    // direct light, the sun's and point and spot lights', not only ambient light: 0 = none
    // (glTF), 1 = all, as games that multiply the base color by an occlusion map before all
    // lighting (the inside of a tree crown stays dark where the sun reaches it). Screen-space
    // ambient occlusion never touches direct light.
    float occlusion_direct = 0.0f;

    // Light the surface gives off itself (lamps, embers, screens, eyes in a flashlight's
    // beam are not this: they reflect). Added after lighting and before fog, so it shows in
    // the dark and feeds bloom. The light is emissive * emissive_strength, times
    // emissive_texture when there is one (a color texture), in the units of other light: a
    // white matte surface facing a sun of color 1 is as bright as emissive 1. Black = none.
    Color emissive{0.0f, 0.0f, 0.0f, 1.0f};
    float emissive_strength = 1.0f;
    TextureHandle emissive_texture;

    // How the wind moves a mesh with this material (0 = not at all). wind_bend: the whole
    // plant leans downwind, by this much times about 3 cm per meter of height at full
    // strength (1 for a tree, more for short plants, which bend more per meter).
    // wind_flutter: every vertex shivers on its own, by this much times about 4 cm (leaves,
    // grass blades). The model's origin counts as the plant's foot.
    float wind_bend = 0.0f;
    float wind_flutter = 0.0f;

    // --- A material shader (docs/en/shaders.md) ---
    // None (id 0): the standard material, set by the fields above. Otherwise the shader's own
    // Surface, Vertex and Light decide the look; of the fields above these still apply: color
    // and texture coordinates (SurfaceInput::color, uv0 times uv_scale), alpha_cutoff, blend,
    // double_sided, casts_ambient_occlusion and the wind's response. The shader's parameters,
    // textures and draw data are set by name: SetShader fills the parameters' and draw data's
    // defaults, SetParameter, SetTexture and SetDrawData change one (false, and `error` when
    // given, for a name the shader does not have or a value of the wrong type). A texture left
    // unset is plain white.
    // The values live in one block shared by copies of the Material, and copied on the first
    // change (so a Material stays cheap to copy and pass by value). Draw data (MaterialDrawData)
    // is what changes per draw rather than per material: copy the Material and set it, or set
    // it per Vegetation level or ground cover layer.
    MaterialShaderHandle shader;
    std::shared_ptr<const MaterialShaderValues> shader_values;

    void SetShader(MaterialShaderHandle material_shader);
    bool SetParameter(const char* name, float value, std::string* error = nullptr);
    bool SetParameter(const char* name, glm::vec2 value, std::string* error = nullptr);
    bool SetParameter(const char* name, glm::vec3 value, std::string* error = nullptr);
    bool SetParameter(const char* name, glm::vec4 value, std::string* error = nullptr);
    bool SetParameter(const char* name, int value, std::string* error = nullptr);
    bool SetParameter(const char* name, unsigned int value, std::string* error = nullptr);
    bool SetParameter(const char* name, const glm::mat4& value, std::string* error = nullptr);
    // One element of an array parameter.
    bool SetParameter(const char* name, int index, glm::vec4 value, std::string* error = nullptr);
    bool SetParameter(const char* name, int index, float value, std::string* error = nullptr);
    bool SetTexture(const char* name, TextureHandle value, std::string* error = nullptr);
    bool SetDrawData(const char* name, float value, std::string* error = nullptr);
    bool SetDrawData(const char* name, glm::vec4 value, std::string* error = nullptr);
    bool SetDrawData(const char* name, int index, glm::vec4 value, std::string* error = nullptr);
    // Sets a value of either block from 32-bit words (a loader that reads values as text: the
    // asset list). `words` must be as many as the value's components.
    bool SetParameterWords(const char* name, const std::uint32_t* words, int count, std::string* error = nullptr);
};

// Identifies a terrain created by Renderer. An id of 0 is never a valid terrain.
struct TerrainHandle {
    std::uint32_t id = 0;
};

// Most ground textures a terrain can mix (TerrainMaterial::layer_count): a layer index is a byte.
constexpr int kMaxTerrainLayers = 256;
// Of those, how many the weight images can cover (TerrainMaterial::weights: layers 0 to 7).
constexpr int kMaxTerrainWeightLayers = 8;

// A picture of the land's color laid over a terrain (an aerial photograph, a painted map): seen from far it
// is the ground's color; near, the ground layers are tinted by it, so its pixels of half a meter do not
// show and the layers' detail does (TerrainMaterial::color_map). Made by poligon/world/land_color.h from a
// cooked land; the renderer only reads it.
//
// `texture` is an array (Renderer::CreateTextureArray with a format and layers) of square layers of
// `layer_pixels` on a side, each with a rim of `margin` pixels around what it covers, so that filtering
// at its edge reads its neighbor's pixels and no seam shows:
// - layer p (p below `background_first`) covers the patch held in page p of a paged terrain
//   (Renderer::CreateTerrainPages), `spacing` meters a pixel; a page holding no color has a transparent
//   layer;
// - the layers from `background_first` on are the whole land's color, coarser (`background_spacing`
//   meters a pixel), cut into `background_tiles_x` x `background_tiles_z` tiles row by row, first
//   along x: what shows where a page has none, and on a terrain of one map.
// Pixels are colors (sRGB); a pixel with alpha 0 has no color and leaves the layers as they are.
// Pixel (i, j) of a layer is centered (i - margin + 0.5, j - margin + 0.5) pixels from the corner of what
// it covers. `land_origin` is the world position of the land's first point (its corner with the smallest
// x and z), from which the patches and the tiles are counted.
struct TerrainColorMap {
    TextureHandle texture;
    int layer_pixels = 0;
    int margin = 0;
    float spacing = 1.0f;
    float background_spacing = 16.0f;
    int background_first = 0;
    int background_tiles_x = 0;
    int background_tiles_z = 0;
    glm::dvec3 land_origin{0.0};
    // The look (Environment::terrain_color_* scale them for every terrain, from a render settings file).
    bool enabled = true;
    // Up to `near_distance` meters from the camera the layers show, tinted; from `far_distance` on the
    // picture alone; in between they blend smoothly.
    float near_distance = 120.0f;
    float far_distance = 600.0f;
    // How much the picture tints the near layers: 0 = not at all, 1 = the layers keep only their detail
    // (their color divided by their own average) and take the picture's color.
    float tint = 0.8f;
};

// How a terrain looks: up to 256 ground textures (layers), each covering the land where the
// material's maps say, and a plain color on slopes too steep for anything to grow.
//
// The layers' textures are two texture arrays of equal-sized images
// (Renderer::CreateTextureArray): image i of `colors` and of `normals` is layer i. Which layer
// lies where comes in one of two ways, both stretched over the whole height map (the first
// corner pixel on its first point, the last on its last):
//
// - Weights (the default): `weights` are two images (is_color = false) whose red, green, blue
//   and alpha hold the weights of layers 0 to 3 (first image) and 4 to 7 (second). Blended
//   smoothly between pixels. MakeTerrainLayerWeights (poligon/world/terrain.h) makes them
//   from the generator's maps and rules. Choose it for up to eight layers.
// - Layer indices: `layer_indices` and `layer_weights` are two images (is_color = false) of the
//   same size; at each pixel the four channels of `layer_indices` are the numbers of four
//   layers (bytes 0 to 255), and the same channels of `layer_weights` how much of each shows
//   (scaled in the shader to add up to 1; a channel of weight 0 adds nothing, whatever its
//   number). Choose it for more than eight layers, or for maps
//   made elsewhere that store ground as "material number per point". Neighboring pixels may
//   name other layers, or the same ones in other channels: the four pixels around a spot
//   are merged by layer and the four strongest layers drawn, so borders stay smooth. Used
//   whenever `layer_indices` is set; `weights` are then ignored.
//
// Where layers meet, the brighter (higher) texture wins over a short distance, as stones poke
// out of sand. A streamed terrain (Renderer::CreateTerrainPages) takes the same two kinds of
// maps per page (Renderer::SetTerrainPage) instead of from the material.
//
// Without weights or indices layer 0 covers everything; without textures the ground is white.
struct TerrainMaterial {
    TerrainMaterial() { std::fill(std::begin(tile_sizes), std::end(tile_sizes), 3.0f); }

    TextureHandle colors;
    TextureHandle normals;  // created with TextureOptions::is_color = false
    int layer_count = 0;
    // Meters after which each layer's texture repeats (3 for every layer by default).
    float tile_sizes[kMaxTerrainLayers];
    // Each texture is also read this many times larger, which takes over with distance and
    // hides the repetition of the near reading.
    float far_tile_scale = 7.0f;
    TextureHandle weights[2];
    // The layer index mode (see above): both set, or neither.
    TextureHandle layer_indices;
    TextureHandle layer_weights;
    // Bare ground on steep slopes, in the weight mode only: in the layer index mode the maps
    // say what lies on steep ground too, and this color is not laid over it.
    Color steep_color{0.42f, 0.34f, 0.22f, 1.0f};
    // The steep color starts to show at the first slope and is all there is at the second;
    // a start of 90 turns it off (when a rock layer covers steep ground instead).
    float steep_start_degrees = 30.0f;
    float steep_end_degrees = 42.0f;
    float roughness = 0.95f;
    // A picture of the land's color over the layers (no texture: none).
    TerrainColorMap color_map;

    // A material shader for the ground (docs/en/shaders.md, Terrain path): shader_material.shader
    // built with MATERIAL_PATH_TERRAIN, its parameters, textures (at most five) and draw data set
    // on shader_material as on any Material. Its Surface usually starts from TerrainSurface, the
    // ground of the fields above. Of shader_material's other fields only `color` applies
    // (SurfaceInput::color). No shader (id 0): the engine's terrain shader.
    Material shader_material;
};

// The ground layers of one patch of a streamed terrain (Renderer::SetTerrainPage,
// Terrain::SetPatch), over the patch's weight points: either two weight images
// (TerrainMaterial::weights' layout) or layer indices with their weights
// (TerrainMaterial::layer_indices' layout). Leave the pointers of the other way nullptr; all
// four nullptr: the page keeps no ground of its own.
struct TerrainPatchGround {
    const Image* low_weights = nullptr;   // layers 0 to 3
    const Image* high_weights = nullptr;  // layers 4 to 7
    const Image* layer_indices = nullptr;
    const Image* layer_weights = nullptr;
};

// How a water surface looks (Renderer::DrawWater). The defaults are clear lake water.
struct WaterMaterial {
    // Share of light lost per meter it travels through the water, per color: red goes
    // first, so deep water turns blue-green and the bottom fades out.
    glm::vec3 absorption{0.45f, 0.12f, 0.08f};
    // How fast, per meter, the water's own color takes over from what lies under it.
    float scattering = 0.35f;
    // Color of the light the water scatters back, lit by the sky and the sun.
    Color color{0.03f, 0.07f, 0.06f, 1.0f};
    // 0 = mirror, larger = blurrier highlight of the sun.
    float roughness = 0.05f;
    // Size of the small waves in meters, and how strongly they tilt the surface. They drift
    // with Environment::wind_direction, faster in a stronger wind.
    float wave_size = 2.0f;
    float wave_strength = 0.1f;
    // How far waves bend the view of what lies under the water (share of the picture).
    float refraction = 0.03f;
    // Water depth in meters over which the surface fades in at the shore.
    float shore_fade = 0.15f;
    // Waves smaller than a pixel become roughness (Toksvig- or LEAN-style): far water at a
    // grazing angle then reflects a blurred, higher and darker sky and less of it, as a real
    // sea does, instead of mirroring the bright sky just over the horizon. Off by default:
    // a calm lake then keeps mirroring its far shore sharply.
    bool far_waves_as_roughness = false;
    // Multiplies everything the water reflects (the sky, what the screen shows, the sun's
    // highlight): 1 = as Fresnel's law gives it, 0 = no reflection at all.
    float reflection = 1.0f;
    // The color of deep water far away, lit as `color` is, taking over from what lies under
    // the water and its own color from far_distance meters out, in full at twice that.
    // far_color.a is how much it takes over in full: 0 = off.
    Color far_color{0.0f, 0.0f, 0.0f, 0.0f};
    float far_distance = 500.0f;

    // A material shader for the water (docs/en/shaders.md, Water path): shader_material.shader
    // built with MATERIAL_PATH_WATER, its parameters, textures (at most six) and draw data set on
    // shader_material as on any Material. Its Surface usually starts from WaterSurface (the waves
    // and the fields above) and its Water, when it has one, from DefaultWater. Of
    // shader_material's other fields only `color` applies (SurfaceInput::color). No shader
    // (id 0): the engine's water shader.
    Material shader_material;
};

// A square piece of a terrain to draw: (x, z) is its corner with the smallest
// coordinates, in world meters. min_height and max_height enclose the land inside it
// (world heights); they are used for culling. `page` is the page of a paged terrain
// (CreateTerrainPages) whose heights it shows; 0 for a terrain of one map.
struct TerrainPatch {
    double x = 0.0;
    double z = 0.0;
    float size = 0.0f;
    float min_height = 0.0f;
    float max_height = 0.0f;
    int page = 0;
};

struct DecalMaterial;  // poligon/render/decal.h
struct GroundStripMaterial;  // poligon/render/ground_strip.h

// At most this many levels in a MeshLodGroup.
inline constexpr int kMaxMeshLods = 8;

// One level of a MeshLodGroup: `mesh` is drawn while the object's origin is at most
// `distance` meters from the camera (and beyond the previous level's distance).
struct MeshLod {
    MeshHandle mesh;
    float distance = 0.0f;
};

// One object's mesh in several levels of detail, nearest and most detailed first, like
// Unity's LODGroup: the farther the object, the simpler the mesh it is drawn with, and
// beyond the last level's distance it is not drawn at all. Over the last `fade_width` of
// each level's range (0.1 = the last tenth) it dissolves into the next by the same dithered
// pattern plants use (see DrawMeshInstances), so that no level pops in. For skinned meshes
// every level is made by CreateSkinnedMesh for the same skeleton and is drawn with the same
// joint matrices. Cooked models give their simpler levels as groups (MakeMeshLodGroup in
// poligon/assets/assets.h).
struct MeshLodGroup {
    std::vector<MeshLod> levels;  // 1 to kMaxMeshLods, distances growing
    float fade_width = 0.1f;
};

// What the last finished frame cost, for checking that culling works and where time goes.
struct FrameStats {
    // Instances, meshes and impostors left out of the picture because the depth of an earlier
    // frame hid them (Environment::occlusion_culling).
    int occlusion_culled = 0;
    // Point and spot lights that lit the frame, and those left out (beyond kMaxLights).
    int lights_drawn = 0;
    int lights_skipped = 0;
    // Time the processor spent in EndFrame preparing the frame (culling, copying instance
    // matrices, recording the commands), in milliseconds, and the time handing the commands
    // to the card took; the latter grows when the card is behind and the processor has to
    // wait for it. Together with the frame time this says whether the processor or the
    // card is the bottleneck.
    float cpu_milliseconds = 0.0f;
    float wait_milliseconds = 0.0f;
    // DrawMesh calls between BeginFrame and EndFrame.
    int meshes_submitted = 0;
    // Of those, how many were at least partly inside the camera's view and were drawn.
    int meshes_drawn = 0;
    // Mesh draws in the shadow pass, summed over the four cascades.
    int shadow_draws = 0;
    // Instances given to DrawMeshInstances, how many of them were inside the camera's
    // view, and how many were drawn into shadow cascades (summed over the cascades).
    int instances_submitted = 0;
    int instances_drawn = 0;
    int shadow_instances = 0;
    // Draw calls the instances needed, over all passes: one per batch and pass, however
    // many instances the batch has.
    int instance_draw_calls = 0;
    // Ground strips at least partly in view.
    int ground_strips_drawn = 0;
    // Draws of each level by DrawMesh and DrawSkinnedMesh with a MeshLodGroup (index =
    // level); an object fading between two levels counts in both.
    int mesh_lod_draws[kMaxMeshLods] = {};
    // Memory of the textures and buffers renderers of this program hold on the graphics card,
    // as the renderer counts what it asks for (exact for its own resources, without what the
    // driver adds; SDL GPU does not report the card's memory).
    std::uint64_t texture_bytes = 0;
    std::uint64_t buffer_bytes = 0;
};

// Where the four shadow cascades end, as distances in front of the camera (see
// Environment::shadow_distance). Lets a caller choose, by distance, which instances cast
// shadows into which cascade.
glm::vec4 ComputeShadowCascadeEnds(float near_plane, float shadow_distance);

// How a batch of instances takes part in a frame.
struct InstanceOptions {
    // Draw the instances in the picture. false: they only cast shadows.
    bool draw_in_view = true;
    // Which shadow cascades the instances are drawn into: bit 0 = nearest cascade ... bit 3
    // = farthest. 0 = they cast no shadow. Lets distant cascades use simpler meshes.
    std::uint8_t shadow_cascades = 0x0F;
    // DrawImpostorInstances only: Material::occlusion_direct for the occlusion baked into the
    // impostor (meshes take it from their material).
    float occlusion_direct = 0.0f;
};
// Instances (DrawMeshInstances, DrawImpostorInstances, Vegetation) carry a brightness that
// multiplies their color: 1 = as the material says. It lives in transform[0][3], unused by
// an ordinary transform, as brightness - 1, so that a plain matrix means 1.
inline void SetInstanceBrightness(glm::mat4& transform, float brightness) { transform[0][3] = brightness - 1.0f; }
inline float GetInstanceBrightness(const glm::mat4& transform) { return transform[0][3] + 1.0f; }

// Identifies an impostor created by Renderer::CreateImpostor. An id of 0 means "none".
struct ImpostorHandle {
    std::uint32_t id = 0;
};

// One piece of a model to bake into an impostor: a mesh, its material, and where it sits in
// the model.
struct ImpostorPart {
    MeshHandle mesh;
    Material material;
    glm::mat4 transform{1.0f};
};

// Pictures of a model taken from many directions, for drawing it far away as one flat card
// that always faces the camera (an "impostor"). Made by Renderer::BakeImpostor, kept in
// files by poligon/render/impostor.h, drawn after Renderer::CreateImpostor.
//
// The pictures lie side by side in two images, frames_per_side x frames_per_side of them.
// Frame (column, row) looks at the model from the direction that the grid point
// (column, row) maps to on the half sphere above it: the middle of the grid looks straight
// down, its edge from the horizon ("hemi-octahedral" layout, see engine/shaders/impostor.hlsli).
// The pictures hold what the surface is, not how it is lit, so an impostor is lit by the
// current sun and sky like everything else.
struct Impostor {
    // Base color (sRGB-encoded); alpha says where the model is.
    Image color;
    // Direction each pixel faces, in the model's own coordinates, as 0..1 per axis; alpha:
    // ambient occlusion (Material::orm_texture and occlusion_texture, 1 = open), spread past
    // the model's outline like the colors. The color's alpha says where the model is.
    Image normal;
    // The materials' MaterialCustom (docs/en/shaders.md, Impostors): four values of 0 to 1 per
    // pixel, as each part's shader packs them, spread past the outline like the colors. Empty
    // when no part's shader has MATERIAL_HAS_CUSTOM; their Light then gets zeros on impostors.
    Image custom;
    int frames_per_side = 0;
    // Middle of the model in its own coordinates, and the radius around it that each frame shows.
    glm::vec3 center{0.0f};
    float radius = 0.0f;
};

// Draws lit meshes. A frame goes through these stages: shadows of the sun, ambient occlusion,
// the scene itself (multisampled, in linear wide-range colors), volumetric fog, bloom, tone
// mapping to an off-screen image. Stages that are turned off are skipped.
// With a window that image is then shown, without one it can only be saved or captured.
// The same pixels are produced in both cases.
//
// Frame order: BeginFrame, any number of DrawMesh, EndFrame. Drawing is recorded by DrawMesh
// and carried out in EndFrame. Meshes entirely outside the camera's view are skipped
// ("frustum culling"), and so are, per shadow cascade, meshes that cannot cast a shadow into it. CaptureFrame and SaveFrameToPng may be called after EndFrame
// and return the frame that was just finished.
// Meshes and textures live until they are destroyed or the Renderer is.
// Unrecoverable problems (no usable graphics device, calls in the wrong order) end the
// process through FatalError.
// --- Render passes of a game (docs/en/shaders.md, Level 3) ---
//
// A render pass runs a game's pass shader (built by poligon_add_render_pass_shader into a
// .pshader) at a fixed point of the frame: a full-screen pass over every pixel, meshes with
// instances, or a compute dispatch. It reads frame resources by name, writes the scene's color
// or images of its own (kept per view: the window and every render target, so histories work),
// and takes parameters and textures set by name on each call.

// Where in the frame a pass runs. The first four run at the scene's drawn size (render_scale)
// with the jittered camera, so TAA smooths what they draw; the last three at the output size.
enum class RenderPassPoint : std::uint8_t {
    AfterOpaque,        // after the scene, ground strips and decals, before water
    AfterWater,         // after water, before clouds and fog
    BeforeBlend,        // after clouds and fog, before blended materials
    AfterBlend,         // after blended materials, before TAA
    BeforeToneMapping,  // after TAA, particles and bloom (the output size with TAA, else the drawn size)
    AfterToneMapping,   // after tone mapping and grading, before the 2D overlay (displayable colors)
    AfterOverlay,       // after the 2D overlay, before the debug windows
};
inline constexpr int kRenderPassPointCount = 7;

// Limits of a render pass shader.
inline constexpr int kMaxRenderPassTextures = 16;        // sampled textures, all names together
inline constexpr int kMaxRenderPassStorageTextures = 8;  // images a compute pass writes
inline constexpr int kMaxRenderPassOutputs = 4;          // SV_Target0 to SV_Target3
inline constexpr int kRenderPassParameterBytes = 1024;   // PassParameters

// Formats of a pass's own images.
enum class RenderPassFormat : std::uint8_t { Rgba8, Rgba16Float, Rg16Float, R16Float, R32Float };

// An image of a pass's own, made per view. Its size is `scale` times the size the pass's point
// runs at (at least 1 pixel).
struct RenderPassTarget {
    std::string name;  // the shader's texture of that name reads it
    RenderPassFormat format = RenderPassFormat::Rgba16Float;
    float scale = 1.0f;
    // Keep last frame's content as NAME_history (two images, swapped every frame). Zero on the
    // first frame, after a resize and after a camera cut (PassHasHistory() in the shader).
    bool history = false;
    // Cleared to zero every frame before the pass's first call writes it (a full-screen or mesh
    // pass's output). Off: the image keeps what it held.
    bool clear = true;
};

// How a full-screen or mesh pass's output is laid onto its image.
enum class RenderPassBlend : std::uint8_t {
    Replace,   // the output replaces the image (alpha too)
    Add,       // rgb added; the image's alpha kept
    Alpha,     // rgb mixed by the output's alpha; the image's alpha kept
};

struct RenderPassOutput {
    // "scene": the frame's color at the pass's point (HDR before tone mapping, displayable
    // after); or the name of one of the pass's targets.
    std::string target = "scene";
    RenderPassBlend blend = RenderPassBlend::Replace;
};

struct RenderPassDesc {
    RenderPassPoint point = RenderPassPoint::AfterOpaque;
    const ShaderPackage* shader = nullptr;  // a render pass package; must outlive the pass
    std::vector<RenderPassTarget> targets;
    // One per SV_Target of the shader's PassOutput, in order (full-screen and mesh passes).
    std::vector<RenderPassOutput> outputs;
    // Mesh passes: draw both sides of every triangle (otherwise back faces are left out).
    bool double_sided = false;
};

// Identifies a pass made by Renderer::CreateRenderPass. An id of 0 is never valid.
struct RenderPassHandle {
    std::uint32_t id = 0;
    const ShaderPackage* package = nullptr;
};

// What one run of a pass gets: parameters and textures by name (checked against the package,
// as Material::SetParameter is), and what it draws.
struct RenderPassCall {
    explicit RenderPassCall(RenderPassHandle pass);

    bool SetParameter(const char* name, float value, std::string* error = nullptr);
    bool SetParameter(const char* name, glm::vec2 value, std::string* error = nullptr);
    bool SetParameter(const char* name, glm::vec3 value, std::string* error = nullptr);
    bool SetParameter(const char* name, glm::vec4 value, std::string* error = nullptr);
    bool SetParameter(const char* name, int value, std::string* error = nullptr);
    bool SetParameter(const char* name, unsigned int value, std::string* error = nullptr);
    bool SetParameter(const char* name, const glm::mat4& value, std::string* error = nullptr);
    bool SetParameter(const char* name, int index, glm::vec4 value, std::string* error = nullptr);
    // A texture the game gives (not a frame resource and not one of the pass's targets).
    bool SetTexture(const char* name, TextureHandle texture, std::string* error = nullptr);

    // Mesh passes: the mesh, and its instances' transforms relative to `origin` (copied when
    // the call is queued).
    MeshHandle mesh;
    glm::dvec3 origin{0.0};
    const glm::mat4* transforms = nullptr;
    int instance_count = 0;
    // Compute passes: thread groups; zero: enough to cover the pass's first storage texture
    // (its size divided by PASS_THREADS_X and _Y, rounded up).
    glm::ivec3 groups{0, 0, 0};

    RenderPassHandle pass;
    std::vector<std::uint8_t> parameters;  // the package's defaults, then what was set
    std::vector<std::pair<std::uint8_t, TextureHandle>> textures;  // sampled slot, texture
};

class Renderer {
public:
    explicit Renderer(const RendererConfig& config);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Triangle list, counter-clockwise front faces.
    MeshHandle CreateMesh(const MeshVertex* vertices, int vertex_count, const std::uint32_t* indices,
                          int index_count);
    // A mesh that bends with a skeleton: `skin` holds one entry per vertex. A skeleton can
    // have at most 256 joints. Draw it with DrawSkinnedMesh.
    MeshHandle CreateSkinnedMesh(const MeshVertex* vertices, const SkinVertex* skin, int vertex_count,
                                 const std::uint32_t* indices, int index_count);
    // The same two with the extra vertex stream (MeshVertexExtra, one per vertex), for material
    // shaders with MATERIAL_VERTEX_EXTRA. A mesh without it drawn with such a material is a
    // fatal error naming both.
    MeshHandle CreateMesh(const MeshVertex* vertices, const MeshVertexExtra* extra, int vertex_count, const std::uint32_t* indices,
                          int index_count);
    MeshHandle CreateSkinnedMesh(const MeshVertex* vertices, const SkinVertex* skin, const MeshVertexExtra* extra, int vertex_count,
                                 const std::uint32_t* indices, int index_count);
    // Cube with edge length 1, centered at the origin. Every face shows the whole texture.
    MeshHandle CreateCubeMesh();
    // Square with edge length 1 in the XZ plane, centered at the origin, facing +Y.
    // The texture's top edge lies along -Z.
    MeshHandle CreatePlaneMesh();
    // Sphere of diameter 1, centered at the origin; the texture goes once around it.
    MeshHandle CreateSphereMesh();

    // Copies a height map to the graphics card: `heights` holds width x depth values, row
    // by row, `spacing` meters apart. `origin` is the world position of the first point;
    // its y is added to every height. See poligon/world/terrain.h, which is the usual way in.
    TerrainHandle CreateTerrain(const float* heights, int width, int depth, float spacing, const glm::dvec3& origin);
    // A terrain streamed in pages (poligon/world/streaming.h): `page_count` square pages of
    // `points` x `points` heights `spacing` meters apart, each with its own ground layer
    // weights of `weight_points` x `weight_points` (0 = the material's weights are used, as
    // for a terrain of one map). The weights cover the page without a rim of `border_points`
    // points on every side (heights kept there only so that the ground's direction at the
    // page's edge is right). Pages are filled while the program runs (SetTerrainPage),
    // outside BeginFrame and EndFrame. All pages of a terrain are drawn by one DrawTerrain
    // call, which costs one draw call per pass however many pages it touches.
    TerrainHandle CreateTerrainPages(int points, int page_count, float spacing, int weight_points, int border_points = 0);
    // Fills a page: `heights` holds points x points values, `origin` is the world position of
    // its first point (its y is added to every height), `weights` two images of
    // weight_points x weight_points (TerrainMaterial::weights' layout) or nullptr.
    // `land_points_x` and `land_points_z` (0 = all): how many points along x and z hold land;
    // the rest (a patch at the world's edge) is never drawn, as beyond a terrain of one map.
    void SetTerrainPage(TerrainHandle terrain, int page, const float* heights, const glm::dvec3& origin, const Image* weights,
                        int land_points_x = 0, int land_points_z = 0);
    // For tools that change a page every frame. All its heights anew, with `room` meters to spare below and
    // above them; a part of its heights (`count_x` x `count_z` from point first_x, first_z on), false and
    // nothing done when one lies beyond what the page has room for; its ground alone, or a part of it (of
    // weights, as it was given).
    void SetTerrainPageHeights(TerrainHandle terrain, int page, const float* heights, const glm::dvec3& origin, float room);
    bool UpdateTerrainPage(TerrainHandle terrain, int page, const float* heights, double origin_y, int first_x, int first_z, int count_x, int count_z);
    void SetTerrainPageGround(TerrainHandle terrain, int page, const TerrainPatchGround& ground);
    void UpdateTerrainPageGround(TerrainHandle terrain, int page, const TerrainPatchGround& ground, int first_x, int first_z, int count_x, int count_z);
    // The same with the page's ground given in either of TerrainMaterial's two ways (see
    // TerrainPatchGround). All pages of a terrain must use the same way; a page given layer
    // indices is drawn in that mode whatever the material says.
    void SetTerrainPage(TerrainHandle terrain, int page, const float* heights, const glm::dvec3& origin,
                        const TerrainPatchGround& ground, int land_points_x = 0, int land_points_z = 0);
    void DestroyTerrain(TerrainHandle terrain);
    // Draws pieces of a terrain. Each patch is one flat grid of 64 x 64 cells stretched
    // over its square and lifted to the land's height, so a large patch is coarse and a
    // small one fine. All patches of a call cost one draw call per pass, and each is culled
    // on its own. Patch corners should lie on height map points. `options`: as for instances
    // (draw_in_view false: the patches only cast shadows, for land a hill hides).
    void DrawTerrain(TerrainHandle terrain, const TerrainMaterial& material, const TerrainPatch* patches, int count,
                     const InstanceOptions& options = InstanceOptions{});
    // Grass and small plants standing on trampled ground are bent flat: instanced meshes
    // whose material bends in the wind (wind_bend above 0) read `map` at their foot, lean
    // over and get lower by its value. The map is copied when its version changes; it must
    // live as long as it is set. nullptr turns it off. See poligon/world/trample.h.
    void SetTrampleMap(const GroundMapSource* map);
    // How much of the sky each place sees (hills, tree crowns): sky light on every surface is
    // darkened by it. Copied when its version changes; it must live as long as it is set.
    // nullptr turns it off. See poligon/world/sky_occlusion.h.
    void SetSkyOcclusion(const GroundMapSource* map);
    // Makes the noise volumes clouds are shaped from (about a second). Otherwise the first
    // frame with Environment::clouds does it; call this while loading to keep that frame short.
    void PrepareClouds();
    // Draws a water surface: usually a flat mesh at the water's level (poligon/world/water.h makes
    // them for lakes). It is drawn after everything else in the scene and reads what was
    // drawn under it: see WaterMaterial and Environment::water_reflection_steps.
    // The mesh is placed at `origin` + `local`, as for DrawMesh.
    void DrawWater(MeshHandle mesh, const glm::dvec3& origin, const glm::mat4& local, const WaterMaterial& material);

    // Copies the image to the graphics card. Textures repeat outside the 0..1 coordinate range.
    TextureHandle CreateTexture(const Image& image, const TextureOptions& options = TextureOptions{});
    // Copies `count` images of the same size into one texture array (used for the layers of a
    // terrain, TerrainMaterial). A shader picks the image by number.
    TextureHandle CreateTextureArray(const Image* images, int count, const TextureOptions& options = TextureOptions{});
    // The same from block-compressed images with their mipmaps (poligon/core/texture_compression.h),
    // as the asset cooker makes them: they are copied as they are. Normal maps in Bc5 hold x
    // and y only; shaders rebuild z.
    TextureHandle CreateTexture(const CompressedImage& image);
    TextureHandle CreateTextureArray(const CompressedImage* images, int count);
    // An array of `count` layers (1 to 4096) of `width` x `height` pixels in `format` with `levels`
    // mipmap levels, each filled later by SetTextureArrayLayer (and every one transparent black
    // until then): for layers that come and go while the program runs, such as a streamed
    // land's color (TerrainColorMap). Block-compressed, every level must be a multiple of 4 wide and high.
    TextureHandle CreateTextureArray(TextureFormat format, bool is_color, int width, int height, int levels, int count);
    // Replaces one layer of such an array: the image must match its size, format and levels.
    // Outside BeginFrame and EndFrame.
    void SetTextureArrayLayer(TextureHandle texture, int layer, const CompressedImage& image);

    // Free a mesh or texture before the renderer is destroyed, to release graphics memory.
    // The handle must not be used afterwards; its number is not given out again.
    // Call outside BeginFrame/EndFrame.
    void DestroyMesh(MeshHandle mesh);
    void DestroyTexture(TextureHandle texture);

    // Copies a color lookup table (poligon/render/color_lut.h) to the graphics card, for
    // PostSettings::lut; DestroyColorLut frees it (outside BeginFrame/EndFrame).
    ColorLutHandle CreateColorLut(const ColorLut& lut);
    void DestroyColorLut(ColorLutHandle lut);

    void BeginFrame(const Camera& camera, const DirectionalLight& light,
                    const Environment& environment = Environment{});

    // --- Render targets: a second camera (a scope, binoculars, a mirror) ---
    // A picture of its own size, drawn by a frame of its own: BeginFrame with the target,
    // draws, EndFrame; then GetRenderTargetTexture gives it as a texture for a material (or
    // DrawImage) in the window's frame. Every pass runs for it as for the window, with its own
    // images and histories: shadows, fog, clouds, ambient occlusion, exposure, and temporal
    // anti-aliasing that follows it frame by frame. Draw it smaller than the window when it
    // is small on screen, and only in the frames it is seen: a target not drawn costs nothing
    // but its memory (ResizeRenderTarget to change its size). Its frame counts in
    // GetFrameStats like any frame, until the next EndFrame. The sky light map is built over
    // the window's frames only; a target uses the window's. Outside BeginFrame and EndFrame.
    RenderTargetHandle CreateRenderTarget(int width, int height);
    void ResizeRenderTarget(RenderTargetHandle target, int width, int height);
    void DestroyRenderTarget(RenderTargetHandle target);
    TextureHandle GetRenderTargetTexture(RenderTargetHandle target) const;
    // Makes a target stand for the window: a program whose main picture is a target shown in one
    // of its debug windows (the level editor). Its frames then build the sky light map and are
    // culled by occlusion, and the window's own are not. id 0 = the window again. Outside
    // BeginFrame and EndFrame.
    void SetMainRenderTarget(RenderTargetHandle target);
    // Copies a target's last finished picture from the graphics card into `image`.
    void CaptureRenderTarget(RenderTargetHandle target, Image& image);
    // A texture as Dear ImGui's ImGui::Image takes it (ImTextureID).
    std::uint64_t GetDebugUiTexture(TextureHandle texture) const;
    // A frame drawn into `target` instead of the window; id 0 is the window.
    void BeginFrame(const Camera& camera, const DirectionalLight& light, const Environment& environment, RenderTargetHandle target);
    // `object_id`: any nonzero number that stays the same for this object from frame to
    // frame (an entity, a physics body). The renderer then remembers where the object was
    // drawn in the previous frame, and temporal anti-aliasing follows it when it moves
    // (motion vectors) instead of smearing it. 0 = the object stands still (plants moving in
    // the wind are followed anyway). Several draws with one id in a frame (the meshes of one
    // model) are told apart by their order.
    //
    // World placement: a Transform (double position, rotation, scale), or a double `origin`
    // with a float matrix `local` relative to it, for what a Transform cannot say (a shear, a
    // model's node inside it): the mesh is placed at origin + local. Either way the renderer
    // subtracts the camera's position in double and draws in float relative to the camera.
    void DrawMesh(MeshHandle mesh, const Transform& transform, const Material& material, std::uint64_t object_id = 0);
    void DrawMesh(MeshHandle mesh, const glm::dvec3& origin, const glm::mat4& local, const Material& material,
                  std::uint64_t object_id = 0);
    // Same, with a plain color and no texture.
    void DrawMesh(MeshHandle mesh, const Transform& transform, Color color);
    void DrawMesh(MeshHandle mesh, const glm::dvec3& origin, const glm::mat4& local, Color color);
    // Draws the level of `group` that the distance from the camera to the transform's origin
    // calls for: two levels while fading from one to the next, none beyond the last level's
    // distance. Returns the level drawn (the nearer one while fading), -1 for none.
    int DrawMesh(const MeshLodGroup& group, const Transform& transform, const Material& material, std::uint64_t object_id = 0);
    int DrawMesh(const MeshLodGroup& group, const glm::dvec3& origin, const glm::mat4& local, const Material& material,
                 std::uint64_t object_id = 0);
    // Draws one mesh many times in a single draw call per pass: `transforms` holds one
    // matrix per copy. This is the way to draw vegetation. Each copy is culled on its own
    // against the camera's view and against each shadow cascade. The matrices are copied,
    // so the array need not outlive the call. Not for skinned meshes.
    // The last value of each matrix ([3][3]), 1 in an ordinary transform, carries a fade
    // between levels of detail: between 0 and 1 that share of the copy's pixels is drawn,
    // between -1 and 0 that share is left out, by a fixed pattern, so that a copy fading out
    // and one fading in at the same place fill each pixel exactly once. Vegetation sets it.
    // [0][3] carries the copy's brightness (SetInstanceBrightness).
    // The matrices are relative to `origin` (a cell's or a region's corner): float stays
    // precise near it, and the renderer moves them to the camera with one double subtraction.
    void DrawMeshInstances(MeshHandle mesh, const Material& material, const glm::dvec3& origin, const glm::mat4* transforms,
                           int count, const InstanceOptions& options = InstanceOptions{});
    // Draws a mesh made by CreateSkinnedMesh in a pose. `joint_matrices` come from
    // ComputeJointMatrices (poligon/animation/animation.h), one per joint of the skeleton; they are
    // copied, so the array need not outlive the call. `transform` places the whole model.
    // `object_id` as in DrawMesh: with it, the previous frame's pose gives motion vectors.
    // The joint matrices are in the model's own space (float), as animation gives them.
    void DrawSkinnedMesh(MeshHandle mesh, const Transform& transform, const Material& material, const glm::mat4* joint_matrices,
                         int joint_count, std::uint64_t object_id = 0);
    void DrawSkinnedMesh(MeshHandle mesh, const glm::dvec3& origin, const glm::mat4& local, const Material& material,
                         const glm::mat4* joint_matrices, int joint_count, std::uint64_t object_id = 0);
    // Same with levels of detail (see DrawMesh with a MeshLodGroup): every level is drawn with
    // these joint matrices. Returns the level drawn, -1 for none.
    int DrawSkinnedMesh(const MeshLodGroup& group, const Transform& transform, const Material& material,
                        const glm::mat4* joint_matrices, int joint_count, std::uint64_t object_id = 0);
    int DrawSkinnedMesh(const MeshLodGroup& group, const glm::dvec3& origin, const glm::mat4& local, const Material& material,
                        const glm::mat4* joint_matrices, int joint_count, std::uint64_t object_id = 0);

    // Photographs a model for an impostor (see Impostor): frames_per_side x frames_per_side
    // pictures of frame_size x frame_size pixels, without perspective. Cut-out materials are
    // cut out as when drawn. Call outside BeginFrame/EndFrame; it waits until the graphics
    // card has finished.
    void BakeImpostor(const ImpostorPart* parts, int count, int frames_per_side, int frame_size, Impostor& impostor);
    // Copies an impostor's pictures to the graphics card.
    ImpostorHandle CreateImpostor(const Impostor& impostor);
    // The same from compressed pictures (as cooked; color with alpha, normal with alpha).
    // `normal_alpha_is_occlusion` false: pictures from before occlusion was baked, whose
    // normal alpha is coverage; they are drawn without occlusion. `custom`: the third picture
    // (Impostor::custom), or nullptr.
    ImpostorHandle CreateImpostor(const CompressedImage& color, const CompressedImage& normal, int frames_per_side,
                                  const glm::vec3& center, float radius, bool normal_alpha_is_occlusion = true,
                                  const CompressedImage* custom = nullptr);
    // Call outside BeginFrame/EndFrame. The handle must not be used afterwards.
    void DestroyImpostor(ImpostorHandle impostor);
    // Draws an impostor once per transform, like DrawMeshInstances: each copy is a card the
    // size of the model facing the camera, showing the four baked pictures nearest to the
    // direction of view blended together. The transforms place the model as they would place
    // its meshes; rotation about the vertical and uniform scale are allowed. Impostors cast
    // no shadows (options.shadow_cascades is ignored): they are meant for distances beyond
    // the shadows' reach. The fade in [3][3] works as for DrawMeshInstances.
    // The transforms are relative to `origin`, as for DrawMeshInstances.
    void DrawImpostorInstances(ImpostorHandle impostor, const glm::dvec3& origin, const glm::mat4* transforms, int count,
                               const InstanceOptions& options = InstanceOptions{});
    // The same, lit by a material's shader (its Light and Ambient, its parameters and textures)
    // as the meshes the impostor was baked from: a material shader with MATERIAL_PATH_IMPOSTOR.
    // Of `material` only the shader and its values are used.
    void DrawImpostorInstances(ImpostorHandle impostor, const glm::dvec3& origin, const glm::mat4* transforms, int count,
                               const InstanceOptions& options, const Material& material);

    // Material shaders (docs/en/shaders.md): a package built by poligon_shader_tool becomes
    // pipelines for every pass and draw path it was built for, here, never at a first draw.
    // Returns an invalid handle (id 0) and fills `error` for a package that is not a material
    // shader or was built for another major version of the shader contract.
    MaterialShaderHandle CreateMaterialShader(const ShaderPackage& package, std::string& error);
    // Frees its pipelines. Materials that use it must not be drawn afterwards. Outside
    // BeginFrame and EndFrame.
    void DestroyMaterialShader(MaterialShaderHandle shader);
    // Exchanges a shader for another package (the same source compiled anew, while it is worked on):
    // every material with the handle is drawn by it from then on. Values keep their places in the block, so
    // when the parameters or textures changed, set materials' values again (AssetLibrary::ReloadMaterialShader
    // does for the models it loaded). On an error the old one stays. Outside BeginFrame and EndFrame.
    bool ReplaceMaterialShader(MaterialShaderHandle shader, const ShaderPackage& package, std::string& error);
    // How many pipelines a material shader made and how long that took.
    struct MaterialShaderInfo {
        int pipeline_count = 0;
        double create_milliseconds = 0.0;
    };
    MaterialShaderInfo GetMaterialShaderInfo(MaterialShaderHandle shader) const;
    // Why DrawMesh (or DrawSkinnedMesh) would refuse to draw the mesh with this material, which is a fatal
    // error there: a shader that was not built for it. Empty: it would not. For materials made of files.
    std::string FindMaterialProblem(const Material& material, MeshHandle mesh, bool skinned) const;
    // Sets a material shader's parameter for every material of that shader that has not set it
    // itself (Material::SetParameter, a `parameter` line of the asset list,
    // PlantSettings::shader_parameters): what the shader's kMaterialDefaults gave until now, for a
    // game's settings that change while it runs (a look file, tuning). Takes effect from the next
    // EndFrame; may be called at any time. False, and `error` when given, for a name the shader
    // does not have or a value of the wrong type (as Material::SetParameter).
    bool SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, float value, std::string* error = nullptr);
    bool SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, glm::vec2 value, std::string* error = nullptr);
    bool SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, glm::vec3 value, std::string* error = nullptr);
    bool SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, glm::vec4 value, std::string* error = nullptr);
    bool SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, int value, std::string* error = nullptr);
    bool SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, unsigned int value, std::string* error = nullptr);
    bool SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, const glm::mat4& value,
                                    std::string* error = nullptr);
    // One element of an array parameter.
    bool SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, int index, glm::vec4 value,
                                    std::string* error = nullptr);

    // Makes a render pass (docs/en/shaders.md, Level 3) from a render pass package: its
    // pipeline here, never at a first draw; its images when it first runs in a view. Returns an
    // invalid handle (id 0) and fills `error` when the package is not a render pass shader, the
    // outputs do not match its PassOutput, a texture name cannot be bound (a target read while
    // written, a history of a target that keeps none, a frame resource of the wrong kind), or a
    // switch does not fit the point. Outside BeginFrame and EndFrame.
    RenderPassHandle CreateRenderPass(const RenderPassDesc& desc, std::string& error);
    // Frees its pipeline and images. Outside BeginFrame and EndFrame.
    void DestroyRenderPass(RenderPassHandle pass);
    // Queues a run of the pass for this frame, at its point; the runs of one point go in the
    // order of the calls. Between BeginFrame and EndFrame.
    void DrawRenderPass(const RenderPassCall& call);
    // A target of a pass in a view (the window, or a render target), as a texture materials and
    // other passes may read: it holds what the pass last wrote there. Outside BeginFrame and
    // EndFrame; the handle stays valid until the pass is destroyed.
    TextureHandle GetRenderPassTexture(RenderPassHandle pass, const char* target, RenderTargetHandle view = RenderTargetHandle{});
    struct RenderPassInfo {
        int pipeline_count = 0;
        double create_milliseconds = 0.0;
    };
    RenderPassInfo GetRenderPassInfo(RenderPassHandle pass) const;

    // View models: what DrawMesh, DrawSkinnedMesh and DrawModel draw between BeginViewModel and
    // EndViewModel is drawn with the view model's own angle of view and near and far planes, and
    // always in front of the rest of the scene (its depth squeezed into the nearest sliver of the
    // depth range): a first-person player's hands and weapon, placed in the world just in front
    // of the camera as anything else, do not sink into a trunk the player stands at and stay at
    // the same place on screen when the camera's angle narrows through a scope. They are lit and
    // shadowed where they are in the world, cast no shadow, take no screen-space ambient
    // occlusion, and are taken as fixed to the camera for TAA (their motion vectors hold only
    // their own animation). Opaque and cut-out materials only. Between BeginFrame and EndFrame.
    // Whether a frame is being drawn: between BeginFrame and EndFrame.
    bool IsInFrame() const;
    void BeginViewModel(const ViewModel& view_model = ViewModel{});
    void EndViewModel();
    void EndFrame();

    // Copies the last finished frame from the graphics card into `image`.
    void CaptureFrame(Image& image);
    // Writes the last finished frame as an 8-bit RGBA PNG. Returns false if the file cannot be written.
    bool SaveFrameToPng(const char* path);

    // Tone mapping, exposure, bloom and the debug view can be changed between frames.
    const PostSettings& GetPostSettings() const;
    void SetPostSettings(const PostSettings& settings);
    // Forgets the frames temporal anti-aliasing has collected, so that the next frame starts
    // fresh. Call it on a cut (teleport, switch of camera); camera jumps of more than 25 m
    // are detected on their own.
    void ResetTemporalHistory();

    // True when debug windows can be drawn: RendererConfig::debug_ui was set and there is a
    // window. Dear ImGui calls are only allowed between BeginFrame and EndFrame of the window's
    // frame, and only when this is true (it is false within a render target's frame).
    bool IsDebugUiActive() const;

    // Counts for the last finished frame.
    FrameStats GetFrameStats() const;

    // "direct3d12" or "vulkan": the backend that is actually in use.
    const char* GetBackendName() const;
    int GetWidth() const;
    int GetHeight() const;
    // The multisample count actually in use (see RendererConfig::msaa_samples).
    int GetMsaaSamples() const;
    // Size of the image the scene is drawn into (smaller than the output with render_scale).
    int GetRenderWidth() const;
    int GetRenderHeight() const;
    // Changes the text in the window's title bar. Does nothing in headless mode.
    void SetWindowTitle(const char* title);
    // First-person mouse look: hides the cursor and keeps it in the window, so the mouse
    // turns the view without ever reaching an edge (SDL's relative mouse mode; Input reads the
    // motion as before, and recordings do not change). The renderer remembers what the game
    // asked for and lets the mouse go by itself while the window has no focus or a debug
    // window wants the mouse (Dear ImGui's WantCaptureMouse), taking it back once neither
    // holds; it checks once per frame, in BeginFrame. Does nothing in headless mode.
    void SetMouseCaptured(bool captured);
    // Whether the mouse is captured now: false in headless mode, or while let go as above.
    bool IsMouseCaptured() const;
    // Shows the game in a window of width x height, or fullscreen with the display switched
    // to that resolution (WindowMode::Fullscreen). The picture is drawn at the new size from
    // the next frame on (every image that depends on it is made again). Call outside
    // BeginFrame/EndFrame. Returns false, and changes nothing, when the display has no mode of
    // exactly that size. Without a window (headless) only the picture's size changes.
    bool SetWindowMode(WindowMode mode, int width, int height);
    WindowMode GetWindowMode() const;
    // Changes the size of the picture (not of the window): every image that depends on it is
    // made again, and temporal anti-aliasing and the clouds start their history afresh. The
    // window can be resized and maximized with the mouse; BeginFrame then calls this with the
    // window's new size, so a game need not. Call outside BeginFrame/EndFrame. Returns false,
    // and changes nothing, for a size below 16 or above 8192 pixels.
    bool Resize(int width, int height);

    // A decal (poligon/render/decal.h): its picture pressed onto the opaque surfaces (grass
    // included) inside the box `transform` makes of the cube from -0.5 to 0.5, along the box's
    // y axis; the picture's x runs along the box's x, its top edge along -z (like
    // CreatePlaneMesh). Lit like a material on those surfaces (sun, shadows, sky light).
    // Decals are laid on in the order of these calls; consecutive calls with the same
    // material are drawn in one call. Meant for hundreds a frame; each costs about the
    // pixels its box covers on screen.
    void DrawDecal(const Transform& transform, const DecalMaterial& material);

    // A road, path or track: a mesh lying roughly on the land (MakeGroundStrip in
    // poligon/world/ground_strip.h), painted onto what the scene shows there, blended by its
    // alpha and lit like the ground under it. Before decals and water, in the order of these
    // calls; no sorting, no shadow. Only faces towards the camera are drawn. One draw call each.
    void DrawGroundStrip(MeshHandle mesh, const glm::dvec3& origin, const glm::mat4& local, const GroundStripMaterial& material);

    // A point or spot light for this frame (see PointLight, SpotLight). Between BeginFrame and
    // EndFrame; at most kMaxLights light the frame, the nearest to the camera.
    void DrawLight(const PointLight& light);
    void DrawLight(const SpotLight& light);

    // Particles (poligon/render/particles.h): `count` cards facing the camera, with one texture
    // (an atlas of pictures, see ParticleOptions) and one way of blending. They are copied and
    // sorted from back to front within the call; calls are drawn in order, after the opaque
    // scene, water and fog. Hidden where the scene is in front of them (by its depth image),
    // softened where they near it. Meant for some thousands a frame.
    // Particle positions are relative to `origin` (the emitter's, see ParticleEmitter::GetOrigin).
    void DrawParticles(TextureHandle texture, const glm::dvec3& origin, const Particle* particles, int count,
                       const ParticleOptions& options = ParticleOptions{});

    // --- 2D over the finished picture (HUD, crosshair, markers, subtitles) ---
    // Positions and sizes in pixels of the output image, (0, 0) at its top-left corner, y down;
    // colors as they should look on screen (sRGB), alpha for transparency. Calls between
    // BeginFrame and EndFrame; drawn after tone mapping (so exposure and grading do not touch
    // them) and before the debug windows, later calls over earlier ones. After Resize the
    // picture simply has the new size in pixels. See poligon/render/overlay.h.
    void DrawRect(const Rect& rect, Color color);
    // A part of a texture (`uv`, 0..1, top-left (0, 0)) stretched over `rect`, times `color`.
    void DrawSprite(TextureHandle texture, const Rect& rect, const Rect& uv, Color color = Color{1.0f, 1.0f, 1.0f, 1.0f});
    // UTF-8 text with the top-left corner of its first line at `position`, `size` pixels a
    // line; a line break character starts a new line. A character the font lacks is drawn as a hollow box.
    void DrawText(FontHandle font, const char* utf8, glm::vec2 position, float size, Color color);
    // Width (of the widest line) and height in pixels that DrawText would cover.
    glm::vec2 MeasureText(FontHandle font, const char* utf8, float size) const;
    // Triangles in pixels (a user interface library's boxes, borders and text: poligon/ui/ui.h), kept until
    // destroyed and drawn any number of times. Colors are premultiplied by alpha, as they look on screen
    // (sRGB); textures drawn with them are read as they are (premultiplied, not converted: make them with
    // TextureOptions::is_color false) and smoothed. `indices` name the vertices, three a triangle.
    Geometry2DHandle CreateGeometry2D(const Vertex2D* vertices, int vertex_count, const int* indices, int index_count);
    void DestroyGeometry2D(Geometry2DHandle geometry);
    // Draws it moved by `translation`, then through `transform` (pixels to pixels; nullptr: none), only
    // inside `scissor` (nullptr: everywhere), with `texture` (id 0: plain white). In the order of the other
    // 2D calls.
    void DrawGeometry2D(Geometry2DHandle geometry, glm::vec2 translation, TextureHandle texture, const Rect* scissor = nullptr,
                        const glm::mat4* transform = nullptr);
    // A font that needs no file: printable ASCII from stb_easy_font, 12 pixels a line, sharp at
    // sizes 12, 24, 36... Always there; for HUD text, debugging and tests.
    FontHandle GetBuiltinFont() const;
    // A font from the contents of a TrueType file: its glyphs (printable ASCII and the Polish
    // letters) are drawn into an atlas at `pixel_height` pixels a line; text at other sizes
    // is scaled from it. The data need not outlive the call. Returns id 0 when the data is not
    // a usable font. (Not "CreateFont": windows.h defines that name as a macro.)
    FontHandle CreateTrueTypeFont(const std::uint8_t* data, size_t size, float pixel_height);
    // Call outside BeginFrame/EndFrame. The built-in font cannot be destroyed.
    void DestroyFont(FontHandle font);

private:
    TextureHandle CreateTextureArray(const CompressedImage* images, int count, bool plain);
    void CreateBuiltinFont();
    // The draws above after the world placement has become a matrix relative to the camera
    // (see poligon/core/math.h); `noise_shift` keeps world-fixed noise (wind gusts) in place.
    void DrawMeshRelative(MeshHandle mesh, const glm::mat4& relative, const Material& material, std::uint64_t object_id,
                          const glm::vec3& noise_shift);
    void DrawSkinnedMeshRelative(MeshHandle mesh, const glm::mat4& relative, const Material& material, const glm::mat4* joint_matrices,
                                 int joint_count, std::uint64_t object_id, const glm::vec3& noise_shift);
    int DrawLodRelative(const MeshLodGroup& group, const glm::mat4& relative, const Material& material, std::uint64_t object_id,
                        const glm::vec3& noise_shift, const glm::mat4* joint_matrices, int joint_count);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace poligon

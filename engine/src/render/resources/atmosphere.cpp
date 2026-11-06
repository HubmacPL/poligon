// The sky from the atmosphere model (Environment::sky_model = SkyModel::Atmosphere): the
// frame's sun and sky colors from the model (ApplyAtmosphere, at BeginFrame), and its tables
// on the graphics card, made on the first frame that needs them and again when the air
// (Environment::rayleigh_scale, aerosol_density, aerosol_height) changes, never per frame. The sky view table is drawn
// by passes/atmosphere_pass.cpp. Also what the drawn sky and clouds are lit by
// (MakeDrawnSky): the scene's sun, or with Environment::sky_brightness the sky's own.

#include "../renderer/renderer_internal.h"
#include "../sky/atmosphere_tables.h"
#include "poligon/render/sky.h"
#include "poligon_shaders/atmosphere_sky_view_frag_dxil.h"
#include "poligon_shaders/atmosphere_sky_view_frag_spirv.h"
#include "poligon_shaders/fullscreen_vert_dxil.h"
#include "poligon_shaders/fullscreen_vert_spirv.h"

namespace poligon {

namespace {

// A table as half floats, four per texel (alpha 1).
std::vector<std::uint16_t> ToHalfFloats(const std::vector<glm::vec3>& values) {
    std::vector<std::uint16_t> halves;
    halves.reserve(values.size() * 4);
    for (const glm::vec3& value : values) {
        halves.push_back(glm::packHalf1x16(value.x));
        halves.push_back(glm::packHalf1x16(value.y));
        halves.push_back(glm::packHalf1x16(value.z));
        halves.push_back(glm::packHalf1x16(1.0f));
    }
    return halves;
}

} // namespace

void Renderer::Impl::ApplyAtmosphere() {
    atmosphere.on = environment.sky_model == SkyModel::Atmosphere;
    if (!atmosphere.on) {
        return;
    }
    if (environment.time_of_day >= 0.0f) {
        light.direction = ComputeSunDirection(environment.time_of_day, environment.day_of_year, environment.latitude);
    }
    AtmosphereSettings air;
    air.rayleigh_scale = environment.rayleigh_scale;
    air.aerosol_density = environment.aerosol_density;
    air.aerosol_height = environment.aerosol_height;
    const bool new_air = !atmosphere.sky_valid || !(air == atmosphere.air);
    // The model's light changes only with the sun and the air; recomputed when either changes.
    if (new_air || light.direction != atmosphere.sky_direction) {
        atmosphere.sky = ComputeSkyLight(light.direction, air);
        atmosphere.sky_direction = light.direction;
        atmosphere.sky_valid = true;
    }
    const SkyLight& sky = atmosphere.sky;
    const glm::vec3 above(light.color.r, light.color.g, light.color.b);
    atmosphere.sun_above_air = above;
    const auto to_color = [](const glm::vec3& value) { return Color{value.x, value.y, value.z, 1.0f}; };
    light.color = to_color(above * sky.sun_at_ground);
    // A highlight color of the sun's own is above the air too, and the air dims it alike.
    light.specular_color = to_color(glm::vec3(light.specular_color.r, light.specular_color.g, light.specular_color.b) * sky.sun_at_ground);
    environment.sky_zenith = to_color(above * sky.zenith);
    environment.sky_horizon = to_color(above * sky.horizon);
    environment.sky_ground = to_color(above * sky.ground);

    using namespace render_internal;
    if (atmosphere.transmittance != nullptr) {
        if (new_air) {
            // New tables into the same textures; the sky light map and the sky mirror map are
            // then captured whole on the next frame instead of a face at a time.
            const std::shared_ptr<const AtmosphereTables> tables = GetAtmosphereTables(air);
            const std::vector<std::uint16_t> transmittance = ToHalfFloats(tables->transmittance);
            UploadTextureLayer(atmosphere.transmittance, 0, transmittance.data(), kTransmittanceWidth, kTransmittanceHeight, 8);
            const std::vector<std::uint16_t> multiple = ToHalfFloats(tables->multiple_scattering);
            UploadTextureLayer(atmosphere.multiple_scattering, 0, multiple.data(), kMultipleScatteringSize, kMultipleScatteringSize, 8);
            atmosphere.air = air;
            sky_radiance_ready = false;
            sky_mirror_ready = false;
        }
        return;
    }
    atmosphere.air = air;
    const std::shared_ptr<const AtmosphereTables> built = GetAtmosphereTables(air);
    const AtmosphereTables& tables = *built;
    const auto create_table = [this](int width, int height, SDL_GPUTextureUsageFlags usage) {
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        info.usage = usage;
        info.width = static_cast<Uint32>(width);
        info.height = static_cast<Uint32>(height);
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        SDL_GPUTexture* texture = CreateTrackedTexture(device, &info);
        if (texture == nullptr) {
            FatalSdlError("cannot create an atmosphere table");
        }
        return texture;
    };
    atmosphere.transmittance = create_table(kTransmittanceWidth, kTransmittanceHeight, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    const std::vector<std::uint16_t> transmittance = ToHalfFloats(tables.transmittance);
    UploadTextureLayer(atmosphere.transmittance, 0, transmittance.data(), kTransmittanceWidth, kTransmittanceHeight, 8);
    atmosphere.multiple_scattering = create_table(kMultipleScatteringSize, kMultipleScatteringSize, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    const std::vector<std::uint16_t> multiple = ToHalfFloats(tables.multiple_scattering);
    UploadTextureLayer(atmosphere.multiple_scattering, 0, multiple.data(), kMultipleScatteringSize, kMultipleScatteringSize, 8);
    atmosphere.sky_view =
        create_table(kSkyViewWidth, kSkyViewHeight, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);

    SDL_GPUShader* vertex = CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, kFullscreenVertDxil, sizeof(kFullscreenVertDxil),
                                         kFullscreenVertSpirv, sizeof(kFullscreenVertSpirv));
    SDL_GPUShader* fragment = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1, kAtmosphereSkyViewFragDxil,
                                           sizeof(kAtmosphereSkyViewFragDxil), kAtmosphereSkyViewFragSpirv,
                                           sizeof(kAtmosphereSkyViewFragSpirv));
    atmosphere.sky_view_pipeline =
        CreateFullscreenPipeline(vertex, fragment, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, FullscreenBlend::Replace);
    SDL_ReleaseGPUShader(device, vertex);
    SDL_ReleaseGPUShader(device, fragment);
}

void Renderer::Impl::ReleaseAtmosphere() {
    for (SDL_GPUTexture* texture : {atmosphere.transmittance, atmosphere.multiple_scattering, atmosphere.sky_view}) {
        if (texture != nullptr) {
            ReleaseTrackedTexture(device, texture);
        }
    }
    if (atmosphere.sky_view_pipeline != nullptr) {
        SDL_ReleaseGPUGraphicsPipeline(device, atmosphere.sky_view_pipeline);
    }
}

SDL_GPUTexture* Renderer::Impl::AtmosphereSkyView() const {
    return atmosphere.on ? atmosphere.sky_view : textures[white_texture.id - 1];
}

SDL_GPUTexture* Renderer::Impl::AtmosphereTransmittance() const {
    return atmosphere.on ? atmosphere.transmittance : textures[white_texture.id - 1];
}

DrawnSky Renderer::Impl::MakeDrawnSky(SDL_GPUTexture* white) const {
    DrawnSky drawn;
    drawn.luminance = white;
    drawn.separate = environment.draw_sky && environment.sky_brightness > 0.0f;
    drawn.zenith = ToVec4(environment.sky_zenith);
    drawn.horizon = ToVec4(environment.sky_horizon);
    drawn.ground = ToVec4(environment.sky_ground);
    if (!drawn.separate) {
        // The scene's sun and sky; the clouds take the sky's light at the sky light's strength.
        drawn.sun_above_air = atmosphere.sun_above_air;
        drawn.sun = ToVec4(light.color);
        drawn.cloud_sky_light = environment.sky_light_intensity;
        return drawn;
    }
    const glm::vec3 own_sun(environment.sky_sun.r, environment.sky_sun.g, environment.sky_sun.b);
    const bool has_own_sun = own_sun.x > 0.0f || own_sun.y > 0.0f || own_sun.z > 0.0f;
    if (atmosphere.on) {
        // The model's sky for this sun: its colors scale with the sun above the air.
        const glm::vec3 above = has_own_sun ? own_sun : atmosphere.sun_above_air;
        const SkyLight& sky = atmosphere.sky;
        drawn.sun_above_air = above;
        drawn.sun = glm::vec4(above * sky.sun_at_ground, 1.0f);
        drawn.zenith = glm::vec4(above * sky.zenith, 1.0f);
        drawn.horizon = glm::vec4(above * sky.horizon, 1.0f);
        drawn.ground = glm::vec4(above * sky.ground, 1.0f);
    } else {
        drawn.sun = has_own_sun ? glm::vec4(own_sun, 1.0f) : ToVec4(light.color);
    }
    // The tone mapping pass multiplies by the exposure; dividing by it here leaves sky_brightness.
    drawn.exposure = glm::vec4(environment.sky_brightness / glm::max(post.exposure, 0.0001f), 0.0f, 0.0f, 0.0f);
    if (post.auto_exposure) {
        // The adapted brightness of the previous frame: this frame's is measured after the sky
        // is drawn. The tone mapping pass then reads the same one (RenderOutputPass).
        drawn.exposure = glm::vec4(drawn.exposure.x, glm::max(post.auto_exposure_target, 0.0001f), post.auto_exposure_min,
                                   post.auto_exposure_max);
        if (has_luminance_history) {
            drawn.luminance = luminance_targets[luminance_index];
        }
    }
    return drawn;
}

} // namespace poligon

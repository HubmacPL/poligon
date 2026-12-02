# Render: the renderer on SDL3 GPU, its HLSL shaders, graphics presets and render settings.
# renderer/: the public API, the frame (EndFrame runs the passes), render targets, pipelines
# and drawing inside a pass, around Renderer::Impl in renderer/renderer_internal.h.
# resources/: what lives on the graphics card. passes/: one file per pass of a frame.
add_library(poligon_render STATIC
  passes/atmosphere_pass.cpp
  passes/blend_pass.cpp
  passes/bloom_pass.cpp
  passes/cloud_pass.cpp
  passes/decal_pass.cpp
  passes/depth_pass.cpp
  passes/fog_pass.cpp
  passes/ground_strip_pass.cpp
  passes/occlusion_pass.cpp
  passes/output_pass.cpp
  passes/particle_pass.cpp
  passes/overlay_pass.cpp
  passes/scene_pass.cpp
  passes/shadow_pass.cpp
  passes/spot_shadow_pass.cpp
  passes/sky_light_pass.cpp
  passes/temporal_aa_pass.cpp
  passes/water_pass.cpp
  renderer/drawing.cpp
  renderer/gtao.cpp
  renderer/material_shaders.cpp
  renderer/occlusion.cpp
  renderer/pipelines.cpp
  renderer/renderer.cpp
  renderer/render_passes.cpp
  renderer/render_targets.cpp
  renderer/targets.cpp
  resources/atmosphere.cpp
  resources/cloud_noise.cpp
  resources/cloud_textures.cpp
  resources/color_luts.cpp
  resources/decals.cpp
  resources/dynamic_buffer.cpp
  resources/fonts.cpp
  resources/ground_strips.cpp
  resources/impostor_file.cpp
  resources/impostors.cpp
  resources/lights.cpp
  resources/meshes.cpp
  resources/overlay.cpp
  resources/particles.cpp
  resources/shader_package.cpp
  resources/shader_package_file.cpp
  resources/terrain.cpp
  resources/textures.cpp
  resources/gpu_memory.cpp
  resources/uploads.cpp
  settings/color_lut.cpp
  settings/graphics_quality.cpp
  settings/material_values.cpp
  settings/render_settings.cpp
  sky/sky.cpp
)
target_link_libraries(poligon_render PUBLIC poligon_core)
target_link_libraries(poligon_render PRIVATE poligon_build_options SDL3::SDL3)
# Dear ImGui draws the debug windows. PUBLIC: games and tools call ImGui:: directly.
target_link_libraries(poligon_render PUBLIC imgui::imgui)
target_include_directories(poligon_render PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)

# Shaders are grouped by what they draw: mesh, terrain, vegetation (impostors), sky (sky and
# clouds), water, post (full-screen passes), overlay (2D over the picture), decals,
# particles; shaders/common holds what several include.
# The public HLSL library (engine/include/poligon/shaders/poligon, installed with the engine
# for games' shaders) and the engine's private shader files (shaders/internal); both on the
# include path of every shader, as "poligon/..." and "poligon_internal/...".
# Cached so that poligon_add_material_shader (cmake/PoligonShaders.cmake) finds them anywhere.
set(POLIGON_SHADER_LIBRARY_DIR ${POLIGON_INCLUDE_DIR}/poligon/shaders CACHE INTERNAL "The engine's public HLSL library")
set(POLIGON_SHADER_INTERNAL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/shaders/internal CACHE INTERNAL "The engine's private shader files")
file(GLOB POLIGON_SHADER_LIBRARY CONFIGURE_DEPENDS ${POLIGON_SHADER_LIBRARY_DIR}/poligon/*.hlsli
     ${POLIGON_SHADER_INTERNAL_DIR}/poligon_internal/*.hlsli)
set(POLIGON_SHADER_SHARED
  ${POLIGON_SHADER_LIBRARY}
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/common/common.hlsli
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/common/lighting.hlsli
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/common/impostor.hlsli
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/common/clouds.hlsli
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/common/atmosphere.hlsli
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/common/lights.hlsli
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/post/agx.hlsli
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/post/gtao_main.hlsli
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/third_party/xegtao/XeGTAO.h
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/third_party/xegtao/XeGTAO.hlsli
  )

# Compiles one HLSL file to DXIL (Direct3D 12) and SPIR-V (Vulkan) and embeds both in the
# engine as byte arrays, so there are no shader files to find at run time.
#   source: path relative to this directory, for example shaders/mesh/mesh.vert.hlsl
#   stage:  vertex, fragment or compute
#   symbol: array name prefix, for example kMeshVert -> kMeshVertDxil, kMeshVertSpirv
#   header: header name prefix, for example mesh_vert -> mesh_vert_dxil.h, mesh_vert_spirv.h
# Arguments after `header` go to the compiler as they are (a warning a third-party header needs off).
function(poligon_embed_shader source stage symbol header)
  if(stage STREQUAL "vertex")
    set(profile vs_6_0)
  elseif(stage STREQUAL "fragment")
    set(profile ps_6_0)
  elseif(stage STREQUAL "compute")
    set(profile cs_6_0)
  else()
    message(FATAL_ERROR "Unknown shader stage: ${stage}")
  endif()

  set(input ${CMAKE_CURRENT_SOURCE_DIR}/${source})
  set(output_dir ${CMAKE_CURRENT_BINARY_DIR}/generated/poligon_shaders)
  set(dxil ${output_dir}/${header}.dxil)
  set(spirv ${output_dir}/${header}.spv)
  set(embed ${POLIGON_CMAKE_DIR}/EmbedBinary.cmake)

  add_custom_command(
    OUTPUT ${output_dir}/${header}_dxil.h ${output_dir}/${header}_spirv.h
    COMMAND ${CMAKE_COMMAND} -E make_directory ${output_dir}
    # Shaders carry [[vk::...]] attributes that only matter for SPIR-V; the DXIL compile would
    # report them as ignored, so that one warning is off here.
    COMMAND ${DIRECTX_DXC_TOOL} -nologo -WX -Wno-ignored-attributes -I ${CMAKE_CURRENT_SOURCE_DIR}/shaders/common -I ${POLIGON_SHADER_LIBRARY_DIR} -I ${POLIGON_SHADER_INTERNAL_DIR} -T ${profile} -E main ${ARGN} -Fo ${dxil} ${input}
    COMMAND ${DIRECTX_DXC_TOOL} -nologo -WX -spirv -I ${CMAKE_CURRENT_SOURCE_DIR}/shaders/common -I ${POLIGON_SHADER_LIBRARY_DIR} -I ${POLIGON_SHADER_INTERNAL_DIR} -T ${profile} -E main ${ARGN} -Fo ${spirv} ${input}
    COMMAND ${CMAKE_COMMAND} -DINPUT=${dxil} -DOUTPUT=${output_dir}/${header}_dxil.h -DSYMBOL=${symbol}Dxil -P ${embed}
    COMMAND ${CMAKE_COMMAND} -DINPUT=${spirv} -DOUTPUT=${output_dir}/${header}_spirv.h -DSYMBOL=${symbol}Spirv -P ${embed}
    # Every shader may include the shared files (shaders/common, and the two fragment shaders
    # others build on), so a change there rebuilds all of them.
    DEPENDS ${input} ${embed} ${POLIGON_SHADER_SHARED}
    COMMENT "Compiling shader ${source}"
    VERBATIM)
  target_sources(poligon_render PRIVATE ${output_dir}/${header}_dxil.h ${output_dir}/${header}_spirv.h)
endfunction()

# Builds one of the engine's material shaders into a shader package with poligon_shader_tool
# (as a game builds its own, docs/en/shaders.md) and embeds the package in the engine.
#   source: path relative to this directory, for example shaders/materials/standard.material.hlsl
#   name:   the package's name
#   symbol: array name, for example kStandardMaterialPackage
#   header: header name prefix, for example standard_material -> standard_material_package.h
#   target (optional): the library the package goes into, poligon_render by default (the world
#           library's far forest has one too); it gets generated/ as a private include folder.
function(poligon_embed_material source name symbol header)
  set(target poligon_render)
  if(ARGC GREATER 4)
    set(target ${ARGV4})
  endif()
  set(input ${CMAKE_CURRENT_SOURCE_DIR}/${source})
  set(output_dir ${CMAKE_CURRENT_BINARY_DIR}/generated/poligon_shaders)
  set(package ${output_dir}/${header}.pshader)
  set(embed ${POLIGON_CMAKE_DIR}/EmbedBinary.cmake)
  add_custom_command(
    OUTPUT ${package} ${output_dir}/${header}_package.h
    COMMAND ${CMAKE_COMMAND} -E make_directory ${output_dir}
    COMMAND $<TARGET_FILE:poligon_shader_tool> material ${input} ${package} --name ${name}
            --library ${POLIGON_SHADER_LIBRARY_DIR} --internal ${POLIGON_SHADER_INTERNAL_DIR}
            --work ${output_dir}/${header}_variants --depfile ${output_dir}/${header}.d
    COMMAND ${CMAKE_COMMAND} -DINPUT=${package} -DOUTPUT=${output_dir}/${header}_package.h -DSYMBOL=${symbol} -P ${embed}
    DEPENDS ${input} ${embed} poligon_shader_tool
    DEPFILE ${output_dir}/${header}.d
    COMMENT "Building material shader ${source}"
    VERBATIM)
  target_sources(${target} PRIVATE ${output_dir}/${header}_package.h)
  target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
endfunction()

poligon_embed_material(shaders/materials/standard.material.hlsl standard kStandardMaterialPackage standard_material)
poligon_embed_material(shaders/materials/terrain.material.hlsl terrain kTerrainMaterialPackage terrain_material)
poligon_embed_material(shaders/materials/water.material.hlsl water kWaterMaterialPackage water_material)

# vegetation
poligon_embed_shader(shaders/vegetation/impostor.vert.hlsl vertex kImpostorVert impostor_vert)
poligon_embed_shader(shaders/vegetation/impostor_depth.frag.hlsl fragment kImpostorDepthFrag impostor_depth_frag)
# sky
poligon_embed_shader(shaders/sky/clouds.frag.hlsl fragment kCloudsFrag clouds_frag)
poligon_embed_shader(shaders/sky/cloud_shadow.frag.hlsl fragment kCloudShadowFrag cloud_shadow_frag)
poligon_embed_shader(shaders/sky/clouds_composite.frag.hlsl fragment kCloudsCompositeFrag clouds_composite_frag)
poligon_embed_shader(shaders/sky/clouds_resolve.frag.hlsl fragment kCloudsResolveFrag clouds_resolve_frag)
poligon_embed_shader(shaders/sky/sky_capture.frag.hlsl fragment kSkyCaptureFrag sky_capture_frag)
poligon_embed_shader(shaders/sky/sky_prefilter.frag.hlsl fragment kSkyPrefilterFrag sky_prefilter_frag)
poligon_embed_shader(shaders/sky/sky.frag.hlsl fragment kSkyFrag sky_frag)
poligon_embed_shader(shaders/sky/atmosphere_sky_view.frag.hlsl fragment kAtmosphereSkyViewFrag atmosphere_sky_view_frag)
# water
poligon_embed_shader(shaders/water/depth_copy.frag.hlsl fragment kDepthCopyFrag depth_copy_frag)
# post
poligon_embed_shader(shaders/decals/decal.vert.hlsl vertex kDecalVert decal_vert)
poligon_embed_shader(shaders/decals/decal.frag.hlsl fragment kDecalFrag decal_frag)
poligon_embed_shader(shaders/decals/ground_strip.vert.hlsl vertex kGroundStripVert ground_strip_vert)
poligon_embed_shader(shaders/decals/ground_strip.frag.hlsl fragment kGroundStripFrag ground_strip_frag)

poligon_embed_shader(shaders/particles/particle.vert.hlsl vertex kParticleVert particle_vert)
poligon_embed_shader(shaders/particles/particle.frag.hlsl fragment kParticleFrag particle_frag)

poligon_embed_shader(shaders/overlay/overlay.vert.hlsl vertex kOverlayVert overlay_vert)
poligon_embed_shader(shaders/overlay/overlay.frag.hlsl fragment kOverlayFrag overlay_frag)
poligon_embed_shader(shaders/overlay/geometry2d.vert.hlsl vertex kGeometry2dVert geometry2d_vert)
poligon_embed_shader(shaders/overlay/geometry2d.frag.hlsl fragment kGeometry2dFrag geometry2d_frag)

poligon_embed_shader(shaders/post/fullscreen.vert.hlsl vertex kFullscreenVert fullscreen_vert)
poligon_embed_shader(shaders/post/tonemap.frag.hlsl fragment kTonemapFrag tonemap_frag)
# AMD's portability header shifts untyped literals, which DXC warns about; the header stays as AMD wrote it.
poligon_embed_shader(shaders/post/sharpen.frag.hlsl fragment kSharpenFrag sharpen_frag -Wno-ambig-lit-shift)
poligon_embed_shader(shaders/post/gtao_prefilter.comp.hlsl compute kGtaoPrefilterComp gtao_prefilter_comp)
poligon_embed_shader(shaders/post/gtao_main_low.comp.hlsl compute kGtaoMainLowComp gtao_main_low_comp)
poligon_embed_shader(shaders/post/gtao_main_medium.comp.hlsl compute kGtaoMainMediumComp gtao_main_medium_comp)
poligon_embed_shader(shaders/post/gtao_main_high.comp.hlsl compute kGtaoMainHighComp gtao_main_high_comp)
poligon_embed_shader(shaders/post/gtao_main_ultra.comp.hlsl compute kGtaoMainUltraComp gtao_main_ultra_comp)
poligon_embed_shader(shaders/post/gtao_denoise.comp.hlsl compute kGtaoDenoiseComp gtao_denoise_comp)
poligon_embed_shader(shaders/post/gtao_apply.frag.hlsl fragment kGtaoApplyFrag gtao_apply_frag)
poligon_embed_shader(shaders/post/fog.frag.hlsl fragment kFogFrag fog_frag)
poligon_embed_shader(shaders/post/fog_composite.frag.hlsl fragment kFogCompositeFrag fog_composite_frag)
poligon_embed_shader(shaders/post/bloom_down.frag.hlsl fragment kBloomDownFrag bloom_down_frag)
poligon_embed_shader(shaders/post/bloom_up.frag.hlsl fragment kBloomUpFrag bloom_up_frag)
poligon_embed_shader(shaders/post/luminance_blocks.frag.hlsl fragment kLuminanceBlocksFrag luminance_blocks_frag)
poligon_embed_shader(shaders/post/occlusion_depth.frag.hlsl fragment kOcclusionDepthFrag occlusion_depth_frag)
poligon_embed_shader(shaders/post/luminance.frag.hlsl fragment kLuminanceFrag luminance_frag)
poligon_embed_shader(shaders/post/exposure.frag.hlsl fragment kExposureFrag exposure_frag)
poligon_embed_shader(shaders/post/taa.frag.hlsl fragment kTaaFrag taa_frag)

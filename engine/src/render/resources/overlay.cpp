// 2D over the finished picture: the public calls that record rectangles, sprites and text
// (Renderer::DrawRect, DrawSprite, DrawText), fonts, and the overlay pipeline. The quads are
// drawn by passes/overlay_pass.cpp.

#include "../renderer/renderer_internal.h"

#include "poligon_shaders/overlay_frag_dxil.h"
#include "poligon_shaders/overlay_frag_spirv.h"
#include "poligon_shaders/overlay_vert_dxil.h"
#include "poligon_shaders/overlay_vert_spirv.h"
#include "poligon_shaders/geometry2d_frag_dxil.h"
#include "poligon_shaders/geometry2d_frag_spirv.h"
#include "poligon_shaders/geometry2d_vert_dxil.h"
#include "poligon_shaders/geometry2d_vert_spirv.h"

namespace poligon {

namespace {

// Colors are given as they look on screen (sRGB); the shader works in linear light.
float ToLinear(float value) {
    return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

glm::vec4 ToLinear(Color color) {
    return glm::vec4(ToLinear(color.r), ToLinear(color.g), ToLinear(color.b), color.a);
}

} // namespace

void Renderer::Impl::CreateOverlayPipeline() {
    SDL_GPUShader* vertex = CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, kOverlayVertDxil, sizeof(kOverlayVertDxil), kOverlayVertSpirv,
                                         sizeof(kOverlayVertSpirv), 1);
    SDL_GPUShader* fragment = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, kOverlayFragDxil, sizeof(kOverlayFragDxil),
                                           kOverlayFragSpirv, sizeof(kOverlayFragSpirv));
    overlay.pipeline = CreateFullscreenPipeline(vertex, fragment, kOutputFormat, FullscreenBlend::Mix);
    SDL_ReleaseGPUShader(device, vertex);
    SDL_ReleaseGPUShader(device, fragment);
    SDL_GPUShader* geometry_vertex = CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, kGeometry2dVertDxil, sizeof(kGeometry2dVertDxil),
                                                  kGeometry2dVertSpirv, sizeof(kGeometry2dVertSpirv), 1);
    SDL_GPUShader* geometry_fragment = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, kGeometry2dFragDxil, sizeof(kGeometry2dFragDxil),
                                                    kGeometry2dFragSpirv, sizeof(kGeometry2dFragSpirv));
    overlay.geometry_pipeline = CreateFullscreenPipeline(geometry_vertex, geometry_fragment, kOutputFormat, FullscreenBlend::Premultiplied);
    SDL_ReleaseGPUShader(device, geometry_vertex);
    SDL_ReleaseGPUShader(device, geometry_fragment);
}

void Renderer::Impl::ReleaseOverlay() {
    SDL_ReleaseGPUGraphicsPipeline(device, overlay.pipeline);
    ReleaseDynamicBuffer(device, overlay.buffer);
    SDL_ReleaseGPUGraphicsPipeline(device, overlay.geometry_pipeline);
    ReleaseDynamicBuffer(device, overlay.geometry_buffer);
}

void Renderer::Impl::AddOverlayQuads(SDL_GPUTexture* texture, bool pixelated, const OverlayQuad* quads, size_t count) {
    if (!in_frame) {
        FatalError("Renderer: 2D drawing (DrawRect, DrawSprite, DrawText) needs BeginFrame first");
    }
    if (count == 0) {
        return;
    }
    const bool last_is_batch = !overlay.items.empty() && !overlay.items.back().geometry;
    if (!last_is_batch || overlay.batches.back().texture != texture || overlay.batches.back().pixelated != pixelated) {
        OverlayBatch batch;
        batch.texture = texture;
        batch.pixelated = pixelated;
        batch.first = static_cast<Uint32>(overlay.quads.size());
        overlay.batches.push_back(batch);
        overlay.items.push_back(OverlayItem{false, overlay.batches.size() - 1});
    }
    overlay.quads.insert(overlay.quads.end(), quads, quads + count);
    overlay.batches.back().count += static_cast<Uint32>(count);
}

const Font* Renderer::Impl::FindFont(FontHandle handle) const {
    if (handle.id == 0 || handle.id > overlay.fonts.size() || !overlay.fonts[handle.id - 1].alive) {
        return nullptr;
    }
    return &overlay.fonts[handle.id - 1];
}

Geometry2DHandle Renderer::CreateGeometry2D(const Vertex2D* vertices, int vertex_count, const int* indices, int index_count) {
    if (vertex_count < 0 || index_count < 0 || index_count % 3 != 0 || (index_count > 0 && (vertices == nullptr || indices == nullptr))) {
        FatalError("Renderer::CreateGeometry2D: vertices, and indices three a triangle");
    }
    std::vector<Geometry2DVertex> triangles;
    triangles.reserve(static_cast<size_t>(index_count));
    for (int i = 0; i < index_count; ++i) {
        if (indices[i] < 0 || indices[i] >= vertex_count) {
            FatalError("Renderer::CreateGeometry2D: an index beyond the vertices");
        }
        const Vertex2D& v = vertices[indices[i]];
        triangles.push_back(Geometry2DVertex{glm::vec2(v.x, v.y), glm::vec2(v.u, v.v),
                                             glm::vec4(v.color[0], v.color[1], v.color[2], v.color[3]) / 255.0f});
    }
    OverlayState& overlay = impl_->overlay;
    for (size_t slot = 0; slot < overlay.geometries.size(); ++slot) {
        if (overlay.geometry_alive[slot] == 0) {
            overlay.geometries[slot] = std::move(triangles);
            overlay.geometry_alive[slot] = 1;
            return Geometry2DHandle{static_cast<std::uint32_t>(slot + 1)};
        }
    }
    overlay.geometries.push_back(std::move(triangles));
    overlay.geometry_alive.push_back(1);
    return Geometry2DHandle{static_cast<std::uint32_t>(overlay.geometries.size())};
}

void Renderer::DestroyGeometry2D(Geometry2DHandle geometry) {
    OverlayState& overlay = impl_->overlay;
    if (geometry.id == 0 || geometry.id > overlay.geometries.size() || overlay.geometry_alive[geometry.id - 1] == 0) {
        FatalError("Renderer::DestroyGeometry2D: invalid or destroyed geometry handle");
    }
    overlay.geometries[geometry.id - 1].clear();
    overlay.geometries[geometry.id - 1].shrink_to_fit();
    overlay.geometry_alive[geometry.id - 1] = 0;
}

void Renderer::DrawGeometry2D(Geometry2DHandle geometry, glm::vec2 translation, TextureHandle texture, const Rect* scissor, const glm::mat4* transform) {
    Impl& impl = *impl_;
    OverlayState& overlay = impl.overlay;
    if (!impl.in_frame) {
        FatalError("Renderer: 2D drawing (DrawGeometry2D) needs BeginFrame first");
    }
    if (geometry.id == 0 || geometry.id > overlay.geometries.size() || overlay.geometry_alive[geometry.id - 1] == 0) {
        FatalError("Renderer::DrawGeometry2D: invalid or destroyed geometry handle");
    }
    const TextureHandle used = texture.id != 0 ? texture : impl.white_texture;
    if (used.id > impl.textures.size() || impl.textures[used.id - 1] == nullptr) {
        FatalError("Renderer::DrawGeometry2D: invalid or destroyed texture handle");
    }
    const std::vector<Geometry2DVertex>& triangles = overlay.geometries[geometry.id - 1];
    if (triangles.empty()) {
        return;
    }
    Geometry2DDraw draw;
    draw.texture = impl.textures[used.id - 1];
    draw.first = static_cast<Uint32>(overlay.geometry_vertices.size());
    draw.count = static_cast<Uint32>(triangles.size());
    draw.translation = translation;
    draw.transform = transform != nullptr ? *transform : glm::mat4(1.0f);
    if (scissor != nullptr) {
        draw.scissor = true;
        const int left = std::clamp(static_cast<int>(std::floor(scissor->x)), 0, impl.config.width);
        const int top = std::clamp(static_cast<int>(std::floor(scissor->y)), 0, impl.config.height);
        const int right = std::clamp(static_cast<int>(std::ceil(scissor->x + scissor->width)), left, impl.config.width);
        const int bottom = std::clamp(static_cast<int>(std::ceil(scissor->y + scissor->height)), top, impl.config.height);
        draw.scissor_rect = SDL_Rect{left, top, right - left, bottom - top};
        if (draw.scissor_rect.w == 0 || draw.scissor_rect.h == 0) {
            return;  // nothing of it would show
        }
    }
    overlay.geometry_vertices.insert(overlay.geometry_vertices.end(), triangles.begin(), triangles.end());
    overlay.geometry_draws.push_back(draw);
    overlay.items.push_back(OverlayItem{true, overlay.geometry_draws.size() - 1});
}

void Renderer::DrawRect(const Rect& rect, Color color) {
    const OverlayQuad quad{glm::vec4(rect.x, rect.y, rect.width, rect.height), glm::vec4(0.0f, 0.0f, 1.0f, 1.0f), ToLinear(color)};
    impl_->AddOverlayQuads(impl_->textures[impl_->white_texture.id - 1], false, &quad, 1);
}

void Renderer::DrawSprite(TextureHandle texture, const Rect& rect, const Rect& uv, Color color) {
    if (texture.id == 0 || texture.id > impl_->textures.size() || impl_->textures[texture.id - 1] == nullptr) {
        FatalError("Renderer::DrawSprite: invalid or destroyed texture handle");
    }
    const OverlayQuad quad{glm::vec4(rect.x, rect.y, rect.width, rect.height), glm::vec4(uv.x, uv.y, uv.x + uv.width, uv.y + uv.height),
                           ToLinear(color)};
    impl_->AddOverlayQuads(impl_->textures[texture.id - 1], false, &quad, 1);
}

void Renderer::DrawText(FontHandle font_handle, const char* utf8, glm::vec2 position, float size, Color color) {
    const Font* font = impl_->FindFont(font_handle);
    if (font == nullptr) {
        FatalError("Renderer::DrawText: invalid or destroyed font handle");
    }
    std::vector<OverlayQuad> glyphs;
    std::vector<OverlayQuad> boxes;
    LayOutText(*font, utf8, position, size, ToLinear(color), &glyphs, &boxes);
    impl_->AddOverlayQuads(impl_->textures[font->texture.id - 1], font->pixelated, glyphs.data(), glyphs.size());
    impl_->AddOverlayQuads(impl_->textures[impl_->white_texture.id - 1], false, boxes.data(), boxes.size());
}

glm::vec2 Renderer::MeasureText(FontHandle font_handle, const char* utf8, float size) const {
    const Font* font = impl_->FindFont(font_handle);
    if (font == nullptr) {
        FatalError("Renderer::MeasureText: invalid or destroyed font handle");
    }
    return LayOutText(*font, utf8, glm::vec2(0.0f), size, glm::vec4(1.0f), nullptr, nullptr);
}

FontHandle Renderer::GetBuiltinFont() const {
    return FontHandle{1};
}

FontHandle Renderer::CreateTrueTypeFont(const std::uint8_t* data, size_t size, float pixel_height) {
    Image atlas;
    Font font;
    if (!BuildTrueTypeFont(data, size, pixel_height, atlas, font)) {
        return FontHandle{};
    }
    TextureOptions options;
    options.generate_mipmaps = false;
    font.texture = CreateTexture(atlas, options);
    font.alive = true;
    impl_->overlay.fonts.push_back(std::move(font));
    return FontHandle{static_cast<std::uint32_t>(impl_->overlay.fonts.size())};
}

void Renderer::DestroyFont(FontHandle font_handle) {
    if (font_handle.id <= 1 || impl_->FindFont(font_handle) == nullptr) {
        FatalError("Renderer::DestroyFont: invalid or destroyed font handle (the built-in font cannot be destroyed)");
    }
    Font& font = impl_->overlay.fonts[font_handle.id - 1];
    DestroyTexture(font.texture);
    font = Font{};
}

void Renderer::CreateBuiltinFont() {
    Image atlas;
    Font font;
    BuildBuiltinFont(atlas, font);
    TextureOptions options;
    options.generate_mipmaps = false;
    font.texture = CreateTexture(atlas, options);
    font.alive = true;
    impl_->overlay.fonts.push_back(std::move(font));
}

} // namespace poligon

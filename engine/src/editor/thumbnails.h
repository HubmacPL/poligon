#pragma once

#include <deque>
#include <functional>
#include <map>
#include <string>

#include "poligon/render/renderer.h"
#include "poligon/scene/scene.h"

namespace poligon {

// Small pictures of prefabs, models and image files for the file browser, made one per frame when they
// are first shown.
class Thumbnails {
public:
    Thumbnails(Renderer& renderer, AssetLibrary* assets, PrefabSource prefabs, MaterialSource materials,
               std::function<void(Scene&)> register_components);

    // The picture, or a handle of 0 while it is not made (it is then made soon) or cannot be. `kind` is
    // "prefab", "model", "material", "material_large" (on a sphere) or "image" (then `name` is the file).
    TextureHandle Get(const std::string& kind, const std::string& name);
    // Makes one that was asked for. Outside BeginFrame and EndFrame.
    void Update();
    // The game's components, when its code was exchanged; nullptr: none (its code is gone).
    void SetComponents(std::function<void(Scene&)> register_components) { register_components_ = std::move(register_components); }
    // Makes one again; the old one is shown until then.
    void Renew(const std::string& kind, const std::string& name);
    // Draws one into a picture of any size. Outside BeginFrame and EndFrame.
    bool Draw(const std::string& kind, const std::string& name, int size, Image& picture);
    // Forgets them all: they are made again when shown (after assets or prefabs changed).
    void Clear();
    // What was wrong with a material when its picture was drawn; empty for nothing.
    std::string GetMaterialError(const std::string& name) const {
        const auto found = material_errors_.find(name);
        return found != material_errors_.end() ? found->second : std::string();
    }

private:
    bool Make(const std::string& kind, const std::string& name, TextureHandle& texture);

    Renderer& renderer_;
    AssetLibrary* assets_;
    PrefabSource prefabs_;
    MaterialSource materials_;
    std::function<void(Scene&)> register_components_;
    std::map<std::string, std::string> material_errors_;
    RenderTargetHandle target_;
    std::map<std::string, TextureHandle> made_;  // "kind name"; a handle of 0: cannot be made
    std::deque<std::pair<std::string, std::string>> asked_;
};

} // namespace poligon

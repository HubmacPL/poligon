#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "poligon/render/renderer.h"

namespace poligon {

class AssetLibrary;

// A material as a file of text, NAME.material: what a surface looks like, made in the editor or by hand
// and used by name (MaterialOverride in poligon/scene/scene.h). It holds only what it sets; the rest is
// as in the material it is put over (a model's own), or the Material's defaults.
//
//     poligon-material 1
//     shader leaves                    # a material shader (docs/en/shaders.md); none: the standard material
//     color 0.8 0.7 0.5 1
//     roughness 0.4
//     texture base_color bark/oak      # a texture of the asset list; "-" for none
//     parameter sway 0.03              # of the shader
//
// The names of the values are those of struct Material (ListMaterialMembers); textures of the standard
// material: base_color, normal, orm, emissive, occlusion; of a shader: its own.

// What one member of the standard material is.
struct MaterialMember {
    std::string name;
    std::string type;     // "color", "float", "int", "bool", "vec2", "choice", "texture", "shader"
    std::string initial;  // its value in a new Material
    std::string description;
    double minimum = 0.0;  // of a number, when minimum < maximum
    double maximum = 0.0;
    std::vector<std::string> choices;
};
const std::vector<MaterialMember>& ListMaterialMembers();

struct MaterialAsset {
    // The shader's name; empty: the standard material.
    std::string shader;
    // What it sets, as text: "roughness", "texture.base_color", "parameter.sway"; in the file's order.
    std::vector<std::pair<std::string, std::string>> values;

    const std::string* Find(const std::string& member) const;
    // Sets one value ("shader" too), checked as far as it can be without the shader; "" as value takes it
    // away.
    bool Set(const std::string& member, const std::string& value, std::string& error);
};

// An unknown word or a wrong value is an error that names the line.
bool ParseMaterial(const std::string& text, MaterialAsset& material, std::string& error);
std::string WriteMaterial(const MaterialAsset& material);

// Where materials come from: their text, by name ("props/gold"). Return false when there is none.
using MaterialSource = std::function<bool(const std::string& name, std::string& text)>;
// The material source that reads FOLDER/NAME.material.
MaterialSource MakeMaterialFolderSource(const std::string& folder);

// Puts a material over another: `material` is what it is put over and becomes what is drawn. Loads its
// shader and textures, so outside BeginFrame and EndFrame. On an error (a shader or a texture that is not
// there, a parameter the shader does not have) everything else is done all the same; the first error is told.
bool ApplyMaterial(const MaterialAsset& asset, Renderer& renderer, AssetLibrary* assets, Material& material, std::string& error);

} // namespace poligon

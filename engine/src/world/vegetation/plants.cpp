#include "poligon/world/plants.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <sstream>
#include <string>

#include "poligon/core/fatal_error.h"
#include "poligon/render/shader_package.h"

namespace poligon {

namespace {

struct Box {
    glm::vec3 min{1.0e30f};
    glm::vec3 max{-1.0e30f};
};

// The model's materials with the kind's wind response and lighting settings.
std::vector<Material> WindyMaterials(const LoadedModel& model, const PlantSettings& settings) {
    std::vector<Material> materials = model.render.materials;
    for (Material& material : materials) {
        material.wind_bend = settings.wind_bend;
        material.wind_flutter = material.alpha_cutoff > 0.0f ? settings.wind_flutter : 0.0f;
        material.normal_up = std::max(material.normal_up, settings.normal_up);
        material.casts_ambient_occlusion = material.casts_ambient_occlusion && settings.casts_ambient_occlusion;
        material.occlusion_direct = std::max(material.occlusion_direct, settings.occlusion_direct);
    }
    // The kind's shader parameters, to every material whose shader has them.
    for (const PlantShaderParameter& given : settings.shader_parameters) {
        bool taken = false;
        for (Material& material : materials) {
            const ShaderParameter* parameter = material.shader.package != nullptr ? material.shader.package->FindParameter(given.name)
                                                                                   : nullptr;
            if (parameter == nullptr) {
                continue;
            }
            std::vector<std::uint32_t> words(given.values.size());
            for (size_t i = 0; i < given.values.size(); ++i) {
                if (parameter->type == ShaderValueType::Float) {
                    std::memcpy(&words[i], &given.values[i], 4);
                } else if (parameter->type == ShaderValueType::Int) {
                    const std::int32_t rounded = static_cast<std::int32_t>(std::lround(given.values[i]));
                    std::memcpy(&words[i], &rounded, 4);
                } else {
                    words[i] = static_cast<std::uint32_t>(std::lround(std::max(given.values[i], 0.0f)));
                }
            }
            std::string error;
            if (!material.SetParameterWords(given.name.c_str(), words.data(), static_cast<int>(words.size()), &error)) {
                FatalError(("MakePlantKind: shader parameter '" + given.name + "': " + error).c_str());
            }
            taken = true;
        }
        if (!taken) {
            FatalError(("MakePlantKind: no material of the model has a shader with the parameter '" + given.name + "'").c_str());
        }
    }
    return materials;
}

} // namespace

PlantKind MakePlantKind(const LoadedModel& loaded, const PlantSettings& settings, Vegetation& vegetation) {
    PlantKind kind;
    kind.settings = settings;
    const Model& model = loaded.model;
    const std::vector<Material> materials = WindyMaterials(loaded, settings);
    const size_t count = model.instances.size();

    // The box around each instance.
    std::vector<Box> boxes(count);
    for (size_t i = 0; i < count; ++i) {
        const ModelInstance& instance = model.instances[i];
        for (const MeshVertex& vertex : model.meshes[static_cast<size_t>(instance.mesh_index)].vertices) {
            const glm::vec3 position = glm::vec3(instance.transform * glm::vec4(vertex.position, 1.0f));
            boxes[i].min = glm::min(boxes[i].min, position);
            boxes[i].max = glm::max(boxes[i].max, position);
        }
    }
    // Groups of instances whose boxes overlap seen from above (or everything, unsplit).
    std::vector<size_t> group(count);
    std::iota(group.begin(), group.end(), size_t{0});
    const auto find_group = [&group](size_t i) {
        while (group[i] != i) {
            i = group[i];
        }
        return i;
    };
    for (size_t a = 0; a < count; ++a) {
        for (size_t b = a + 1; b < count; ++b) {
            const bool overlap = boxes[a].min.x < boxes[b].max.x && boxes[b].min.x < boxes[a].max.x &&
                                 boxes[a].min.z < boxes[b].max.z && boxes[b].min.z < boxes[a].max.z;
            if (!settings.split_variants || overlap) {
                group[find_group(b)] = find_group(a);
            }
        }
    }

    for (size_t root = 0; root < count; ++root) {
        if (find_group(root) != root) {
            continue;
        }
        Box box;
        std::vector<std::string> node_names;
        for (size_t i = 0; i < count; ++i) {
            if (find_group(i) == root) {
                box.min = glm::min(box.min, boxes[i].min);
                box.max = glm::max(box.max, boxes[i].max);
                node_names.push_back(model.instances[i].node_name);
            }
        }
        const glm::mat4 to_foot = glm::translate(
            glm::mat4(1.0f), {settings.keep_origin ? 0.0f : -(box.min.x + box.max.x) * 0.5f, -box.min.y,
                              settings.keep_origin ? 0.0f : -(box.min.z + box.max.z) * 0.5f});
        PlantVariant variant;
        variant.height = box.max.y - box.min.y;
        variant.half_width = {(box.max.x - box.min.x) * 0.5f, (box.max.z - box.min.z) * 0.5f};

        // Level 0: the full model's meshes of this group.
        std::vector<VegetationLevel> levels;
        VegetationLevel full;
        for (size_t i = 0; i < count; ++i) {
            if (find_group(i) != root) {
                continue;
            }
            const size_t mesh_index = static_cast<size_t>(model.instances[i].mesh_index);
            full.parts.push_back({loaded.render.meshes[mesh_index],
                                  materials[static_cast<size_t>(loaded.render.mesh_material_index[mesh_index])],
                                  to_foot * model.instances[i].transform});
        }
        levels.push_back(full);
        // Simpler levels: nodes named like this group's, materials matched by name.
        for (size_t lod = 0; lod < loaded.lod_models.size(); ++lod) {
            const Model& simpler = loaded.lod_models[lod];
            VegetationLevel level;
            for (const ModelInstance& instance : simpler.instances) {
                if (std::find(node_names.begin(), node_names.end(), instance.node_name) == node_names.end()) {
                    continue;
                }
                const ModelMesh& mesh = simpler.meshes[static_cast<size_t>(instance.mesh_index)];
                const std::string& material_name = simpler.materials[static_cast<size_t>(mesh.material_index)].name;
                size_t material_index = 0;
                for (size_t m = 0; m < model.materials.size(); ++m) {
                    if (model.materials[m].name == material_name) {
                        material_index = m;
                        break;
                    }
                }
                level.parts.push_back({loaded.lod_meshes[lod][static_cast<size_t>(instance.mesh_index)], materials[material_index],
                                       to_foot * instance.transform});
            }
            if (!level.parts.empty()) {
                levels.push_back(level);
            }
        }
        // Distances: one per level in order, the impostor taking the last.
        const std::vector<float>& distances = settings.level_distances;
        const auto distance_at = [&distances](size_t index) {
            return distances.empty() ? 150.0f : distances[std::min(index, distances.size() - 1)];
        };
        const size_t mesh_levels = levels.size();
        for (size_t i = 0; i < mesh_levels; ++i) {
            levels[i].max_distance = distance_at(i);
        }
        // Missing simpler levels: the last mesh level reaches as far as they would have.
        const size_t wanted_mesh_levels = 1 + loaded.lod_models.size();
        if (mesh_levels < wanted_mesh_levels) {
            levels.back().max_distance = distance_at(wanted_mesh_levels - 1);
        }
        if (loaded.impostor.id != 0 && distances.size() > wanted_mesh_levels) {
            VegetationLevel far;
            far.impostor = loaded.impostor;
            for (const Material& material : materials) {
                far.occlusion_direct = std::max(far.occlusion_direct, material.occlusion_direct);
                // The first material whose shader draws impostors lights the impostor (its leaves).
                if (far.impostor_material.shader.id == 0 && material.shader.package != nullptr &&
                    (material.shader.package->paths & kShaderPathImpostor) != 0) {
                    far.impostor_material = material;
                }
            }
            far.max_distance = distance_at(wanted_mesh_levels);
            levels.push_back(far);
        } else if (settings.distance_without_impostor > 0.0f) {
            levels.back().max_distance = settings.distance_without_impostor;
        }
        variant.species.levels = std::move(levels);
        variant.species.shadow_distance = settings.shadow_distance;
        variant.species.shadow_level_bias = settings.shadow_level_bias;
        variant.species_id = vegetation.AddSpecies(variant.species);
        kind.variants.push_back(std::move(variant));
    }
    return kind;
}

BodyHandle AddPlantCollider(PhysicsWorld& physics, const PlantKind& kind, const PlantVariant& variant, const glm::dvec3& foot,
                            float turn, float scale) {
    BodySettings body;
    body.rotation = glm::angleAxis(turn, glm::vec3(0.0f, 1.0f, 0.0f));
    if (kind.settings.collider == PlantCollider::Trunk) {
        const float half_height = std::min(variant.height * scale * 0.5f, 4.0f);
        body.position = foot + glm::dvec3(0.0f, half_height - 0.5f, 0.0f);
        return physics.AddCylinder(half_height, kind.settings.trunk_radius * scale, body);
    } else if (kind.settings.collider == PlantCollider::Block) {
        // Somewhat smaller than the box around the model, whose corners are mostly air.
        const glm::vec3 half_size{variant.half_width.x * scale * 0.8f, variant.height * scale * 0.45f,
                                  variant.half_width.y * scale * 0.8f};
        body.position = foot + glm::dvec3(0.0f, variant.height * scale * 0.5f, 0.0f);
        return physics.AddBox(half_size, body);
    }
    return BodyHandle{};
}

namespace {

struct PlantPatchData : PatchData {
    std::vector<PlacedPlant> plants;
};

// The patch's plants, from the planter, over the patch's rectangle of the land.
std::unique_ptr<PatchData> PlantPatch(LandSource& land, const Planter& planter, PatchCoord patch) {
    const LandInfo& info = land.GetInfo();
    const std::shared_ptr<const LandPatch> patch_land = land.GetPatch(patch);
    const float size = static_cast<float>(info.grid.patch_size);
    const glm::vec2 low(static_cast<float>(patch.x) * size, static_cast<float>(patch.z) * size);
    const glm::vec2 high(std::min(low.x + size, info.size_x), std::min(low.y + size, info.size_z));
    auto data = std::make_unique<PlantPatchData>();
    planter(*patch_land, low, high, data->plants);
    return data;
}

} // namespace

PlantPatchSource::PlantPatchSource(Vegetation& vegetation, LandSource& land, Planter planter)
    : vegetation_(vegetation), land_(land), planter_(std::move(planter)) {}

std::unique_ptr<PatchData> PlantPatchSource::Load(PatchCoord patch) {
    return PlantPatch(land_, planter_, patch);
}

void PlantPatchSource::Attach(PatchCoord, std::unique_ptr<PatchData> data) {
    for (const PlacedPlant& plant : static_cast<PlantPatchData&>(*data).plants) {
        const PlantVariant& variant = plant.kind->variants[static_cast<size_t>(plant.variant)];
        vegetation_.AddInstance(variant.species_id,
                                Transform(plant.foot, glm::angleAxis(plant.turn, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(plant.scale)),
                                plant.brightness);
    }
}

void PlantPatchSource::Detach(PatchCoord patch) {
    const LandInfo& info = land_.GetInfo();
    const glm::dvec2 low = glm::dvec2(info.world_origin.x, info.world_origin.z) +
                           glm::dvec2(static_cast<double>(patch.x), static_cast<double>(patch.z)) * info.grid.patch_size;
    vegetation_.RemoveInstancesInRectangle(low, low + glm::dvec2(info.grid.patch_size));
}

PlantColliderSource::PlantColliderSource(PhysicsWorld& physics, LandSource& land, Planter planter)
    : physics_(physics), land_(land), planter_(std::move(planter)) {}

std::unique_ptr<PatchData> PlantColliderSource::Load(PatchCoord patch) {
    return PlantPatch(land_, planter_, patch);
}

void PlantColliderSource::Attach(PatchCoord patch, std::unique_ptr<PatchData> data) {
    std::vector<BodyHandle>& bodies = bodies_[patch];
    for (const PlacedPlant& plant : static_cast<PlantPatchData&>(*data).plants) {
        const PlantVariant& variant = plant.kind->variants[static_cast<size_t>(plant.variant)];
        const BodyHandle body = AddPlantCollider(physics_, *plant.kind, variant, plant.foot, plant.turn, plant.scale);
        if (body.id != 0) {
            bodies.push_back(body);
        }
    }
}

void PlantColliderSource::Detach(PatchCoord patch) {
    const auto found = bodies_.find(patch);
    if (found == bodies_.end()) {
        return;
    }
    for (const BodyHandle body : found->second) {
        physics_.RemoveBody(body);
    }
    bodies_.erase(found);
}

int PlantColliderSource::GetBodyCount() const {
    int count = 0;
    for (const auto& [patch, bodies] : bodies_) {
        count += static_cast<int>(bodies.size());
    }
    return count;
}

bool ParsePlantSettings(const std::string& text, PlantSettings& settings, std::string& error) {
    PlantSettings parsed;
    std::istringstream stream(text);
    std::string line;
    int line_number = 0;
    const auto fail = [&](const std::string& message) {
        error = "line " + std::to_string(line_number) + ": " + message;
        return false;
    };
    bool header_seen = false;
    while (std::getline(stream, line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::istringstream words(line);
        std::string key;
        if (!(words >> key) || key[0] == '#') {
            continue;
        }
        std::vector<std::string> values;
        for (std::string word; words >> word;) {
            values.push_back(word);
        }
        if (!header_seen) {
            if (key != "poligon-plant" || values.size() != 1 || values[0] != "1") {
                return fail("the file must start with \"poligon-plant 1\"");
            }
            header_seen = true;
            continue;
        }
        if (key == "plant_collider") {
            if (values.size() != 1 || (values[0] != "none" && values[0] != "trunk" && values[0] != "block")) {
                return fail("\"plant_collider\" takes none, trunk or block");
            }
            parsed.collider = values[0] == "none"    ? PlantCollider::None
                              : values[0] == "trunk" ? PlantCollider::Trunk
                                                     : PlantCollider::Block;
            continue;
        }
        if (key == "plant_split" || key == "plant_keep_origin" || key == "plant_casts_ambient_occlusion") {
            if (values.size() != 1 || (values[0] != "0" && values[0] != "1")) {
                return fail("\"" + key + "\" takes 0 or 1");
            }
            (key == "plant_split"         ? parsed.split_variants
             : key == "plant_keep_origin" ? parsed.keep_origin
                                          : parsed.casts_ambient_occlusion) = values[0] == "1";
            continue;
        }
        std::vector<float> numbers;
        for (size_t i = key == "plant_parameter" ? 1 : 0; i < values.size(); ++i) {
            char* end = nullptr;
            numbers.push_back(std::strtof(values[i].c_str(), &end));
            if (*end != '\0' || !std::isfinite(numbers.back())) {
                return fail("\"" + values[i] + "\" is not a number");
            }
        }
        if (key == "plant_parameter") {
            if (numbers.empty()) {
                return fail("\"plant_parameter\" takes a name and its values");
            }
            parsed.shader_parameters.push_back({values[0], numbers});
        } else if (key == "plant_distances") {
            float previous = 0.0f;
            for (const float distance : numbers) {
                if (!(distance > previous)) {
                    return fail("\"plant_distances\" takes how far each level reaches, each further than the one before");
                }
                previous = distance;
            }
            if (numbers.empty()) {
                return fail("\"plant_distances\" needs at least one distance");
            }
            parsed.level_distances = numbers;
        } else if (key == "plant_wind") {
            if (numbers.size() != 2) {
                return fail("\"plant_wind\" takes bend and flutter");
            }
            parsed.wind_bend = numbers[0];
            parsed.wind_flutter = numbers[1];
        } else {
            float* value = key == "plant_distance_without_impostor" ? &parsed.distance_without_impostor
                           : key == "plant_shadow_distance"         ? &parsed.shadow_distance
                           : key == "plant_normal_up"               ? &parsed.normal_up
                           : key == "plant_occlusion_direct"        ? &parsed.occlusion_direct
                           : key == "plant_trunk_radius"            ? &parsed.trunk_radius
                                                                    : nullptr;
            if (numbers.size() != 1 || (value == nullptr && key != "plant_shadow_bias")) {
                return fail("\"" + key + "\" is not a plant setting with one number");
            }
            if (value != nullptr) {
                *value = numbers[0];
            } else {
                parsed.shadow_level_bias = static_cast<int>(numbers[0]);
            }
        }
    }
    if (!header_seen) {
        error = "the file is empty";
        return false;
    }
    settings = std::move(parsed);
    return true;
}

bool LoadPlantSettings(const AssetLibrary& library, const std::string& model, PlantSettings& settings, std::string& error) {
    std::vector<std::uint8_t> bytes;
    if (!library.ReadFile(model + ".pplant", bytes)) {
        settings = PlantSettings();
        return true;
    }
    if (!ParsePlantSettings(std::string(bytes.begin(), bytes.end()), settings, error)) {
        error = model + ".pplant: " + error;
        return false;
    }
    return true;
}

} // namespace poligon

// Strokes painted on a level's land: as text, and put over its patches.
#include "poligon/world/land_strokes.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

namespace poligon {

namespace {

const struct {
    const char* name;
    LandStroke::Kind kind;
} kKinds[] = {{"raise", LandStroke::Kind::Raise},   {"flatten", LandStroke::Kind::Flatten}, {"smooth", LandStroke::Kind::Smooth},
              {"ground", LandStroke::Kind::Ground}, {"clear", LandStroke::Kind::Clear},     {"plant", LandStroke::Kind::Plant}};

// As short as reads back exactly.
std::string FormatNumber(float value) {
    char text[64];
    const std::to_chars_result result = std::to_chars(text, text + sizeof(text), value);
    return std::string(text, result.ptr);
}

// How far around a smooth stroke's place heights are averaged.
float SmoothReach(const LandStroke& stroke) {
    return glm::clamp(stroke.radius * 0.25f, 2.0f, 16.0f);
}

} // namespace

float LandStroke::GetWeight(glm::vec2 place) const {
    if (points.empty() || radius <= 0.0f) {
        return 0.0f;
    }
    float nearest = 1.0e30f;
    for (size_t i = 0; i < points.size(); ++i) {
        const glm::vec2 from = points[i];
        glm::vec2 closest = from;
        if (i + 1 < points.size()) {
            const glm::vec2 along = points[i + 1] - from;
            const float length = glm::dot(along, along);
            if (length > 0.0f) {
                closest = from + along * glm::clamp(glm::dot(place - from, along) / length, 0.0f, 1.0f);
            }
        } else if (points.size() > 1) {
            continue;  // the last point ends the last piece
        }
        const glm::vec2 away = place - closest;
        nearest = glm::min(nearest, glm::dot(away, away));
    }
    const float share = std::sqrt(nearest) / radius;
    if (share >= 1.0f) {
        return 0.0f;
    }
    const float inner = 1.0f - glm::clamp(falloff, 0.0f, 1.0f);
    if (share <= inner) {
        return 1.0f;
    }
    const float t = 1.0f - (share - inner) / (1.0f - inner);
    return t * t * (3.0f - 2.0f * t);
}

void LandStroke::GetBounds(glm::vec2& low, glm::vec2& high) const {
    low = glm::vec2(1.0e30f);
    high = glm::vec2(-1.0e30f);
    for (const glm::vec2& point : points) {
        low = glm::min(low, point);
        high = glm::max(high, point);
    }
    low -= glm::vec2(radius);
    high += glm::vec2(radius);
}

const char* GetLandStrokeName(LandStroke::Kind kind) {
    for (const auto& entry : kKinds) {
        if (entry.kind == kind) {
            return entry.name;
        }
    }
    return "";
}

bool FindLandStrokeKind(const std::string& name, LandStroke::Kind& kind) {
    for (const auto& entry : kKinds) {
        if (name == entry.name) {
            kind = entry.kind;
            return true;
        }
    }
    return false;
}

std::string CheckLandStroke(const LandStroke& stroke) {
    const auto finite = [](float value) { return std::isfinite(value); };
    if (stroke.points.empty()) {
        return "a stroke has at least one point";
    }
    for (const glm::vec2& point : stroke.points) {
        if (!finite(point.x) || !finite(point.y)) {
            return "a point is no number";
        }
    }
    if (!finite(stroke.radius) || stroke.radius < 0.5f || stroke.radius > 500.0f) {
        return "radius is 0.5 to 500 m";
    }
    if (!finite(stroke.falloff) || stroke.falloff < 0.0f || stroke.falloff > 1.0f) {
        return "falloff is 0 to 1";
    }
    if (stroke.kind == LandStroke::Kind::Raise ? !finite(stroke.strength) || std::fabs(stroke.strength) > 1000.0f
                                               : !finite(stroke.strength) || stroke.strength < 0.0f || stroke.strength > 1.0f) {
        return stroke.kind == LandStroke::Kind::Raise ? "strength is meters, -1000 to 1000" : "strength is 0 to 1";
    }
    if (!finite(stroke.height)) {
        return "height is no number";
    }
    if ((stroke.kind == LandStroke::Kind::Ground || stroke.kind == LandStroke::Kind::Plant) && stroke.what.empty()) {
        return stroke.kind == LandStroke::Kind::Ground ? "a ground stroke names a layer by its texture" : "a plant stroke names a kind of plant";
    }
    return std::string();
}

bool ParseLandStrokes(const std::string& text, LandStrokes& strokes, std::string& error) {
    strokes.clear();
    std::istringstream stream(text);
    int number = 0;
    bool started = false;
    std::shared_ptr<LandStroke> open;
    const auto fail = [&](const std::string& reason) {
        error = "line " + std::to_string(number) + ": " + reason;
        return false;
    };
    for (std::string line; std::getline(stream, line);) {
        ++number;
        const size_t comment = line.find('#');
        std::istringstream words(line.substr(0, comment));
        std::string word;
        if (!(words >> word)) {
            continue;
        }
        if (!started) {
            std::string version;
            if (word != "poligon-strokes" || !(words >> version) || version != "1") {
                return fail("the file must start with \"poligon-strokes 1\"");
            }
            started = true;
            continue;
        }
        if (word == "stroke") {
            std::string kind;
            words >> kind;
            if (open != nullptr) {
                return fail("the stroke before has no \"end\"");
            }
            open = std::make_shared<LandStroke>();
            if (!FindLandStrokeKind(kind, open->kind)) {
                return fail("\"" + kind + "\" is no kind of stroke (raise, flatten, smooth, ground, clear, plant)");
            }
            words >> open->what;
            continue;
        }
        if (open == nullptr) {
            return fail("\"" + word + "\" outside a stroke");
        }
        if (word == "end") {
            const std::string wrong = CheckLandStroke(*open);
            if (!wrong.empty()) {
                return fail(wrong);
            }
            strokes.push_back(open);
            open.reset();
            continue;
        }
        std::vector<float> values;
        for (std::string value; words >> value;) {
            float read = 0.0f;
            const std::from_chars_result result = std::from_chars(value.data(), value.data() + value.size(), read);
            if (result.ec != std::errc() || result.ptr != value.data() + value.size()) {
                return fail("\"" + value + "\" is not a number");
            }
            values.push_back(read);
        }
        if (word == "points") {
            if (values.empty() || values.size() % 2 != 0) {
                return fail("points are x and z in turn");
            }
            for (size_t i = 0; i < values.size(); i += 2) {
                open->points.emplace_back(values[i], values[i + 1]);
            }
            continue;
        }
        float* value = word == "radius" ? &open->radius : word == "strength" ? &open->strength : word == "falloff" ? &open->falloff : word == "height" ? &open->height : nullptr;
        if (value == nullptr) {
            return fail("unknown word \"" + word + "\"");
        }
        if (values.size() != 1) {
            return fail(word + " takes one number");
        }
        *value = values[0];
    }
    if (!started && !text.empty()) {
        error = "the file must start with \"poligon-strokes 1\"";
        return false;
    }
    if (open != nullptr) {
        return fail("the stroke has no \"end\"");
    }
    return true;
}

std::string WriteLandStrokes(const LandStrokes& strokes) {
    std::string text = "poligon-strokes 1\n";
    for (const std::shared_ptr<const LandStroke>& shared : strokes) {
        const LandStroke& stroke = *shared;
        text += std::string("stroke ") + GetLandStrokeName(stroke.kind) + (stroke.what.empty() ? "" : " " + stroke.what) + "\n";
        text += "radius " + FormatNumber(stroke.radius) + "\nstrength " + FormatNumber(stroke.strength) + "\nfalloff " + FormatNumber(stroke.falloff) + "\n";
        if (stroke.kind == LandStroke::Kind::Flatten) {
            text += "height " + FormatNumber(stroke.height) + "\n";
        }
        for (size_t i = 0; i < stroke.points.size(); i += 8) {
            text += "points";
            for (size_t k = i; k < std::min(i + 8, stroke.points.size()); ++k) {
                text += " " + FormatNumber(stroke.points[k].x) + " " + FormatNumber(stroke.points[k].y);
            }
            text += "\n";
        }
        text += "end\n";
    }
    return text;
}

bool LoadLandStrokes(const std::string& path, LandStrokes& strokes, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot open " + path;
        return false;
    }
    std::ostringstream stream;
    stream << file.rdbuf();
    if (!ParseLandStrokes(stream.str(), strokes, error)) {
        error = path + ": " + error;
        return false;
    }
    return true;
}

// --- Over the land ---

namespace {

bool Overlaps(const LandStroke& stroke, glm::vec2 low, glm::vec2 high, float more = 0.0f) {
    glm::vec2 stroke_low;
    glm::vec2 stroke_high;
    stroke.GetBounds(stroke_low, stroke_high);
    return stroke_low.x - more < high.x && stroke_high.x + more > low.x && stroke_low.y - more < high.y && stroke_high.y + more > low.y;
}

// Heights over a rectangle of the land's points, with the strokes put over them in their order.
void PutHeights(const LandStrokes& strokes, HeightMap& map) {
    const float spacing = map.spacing;
    const glm::vec2 low(static_cast<float>(map.first_x) * spacing, static_cast<float>(map.first_z) * spacing);
    const glm::vec2 high = low + glm::vec2(map.GetSizeX(), map.GetSizeZ());
    for (const std::shared_ptr<const LandStroke>& shared : strokes) {
        const LandStroke& stroke = *shared;
        if (!stroke.IsHeight() || !Overlaps(stroke, low, high)) {
            continue;
        }
        glm::vec2 stroke_low;
        glm::vec2 stroke_high;
        stroke.GetBounds(stroke_low, stroke_high);
        const auto first = [&](float from, int map_first) { return std::max(0, static_cast<int>(std::floor(from / spacing)) - map_first); };
        const auto last = [&](float to, int map_first, int count) { return std::min(count - 1, static_cast<int>(std::ceil(to / spacing)) - map_first); };
        const int x0 = first(stroke_low.x, map.first_x);
        const int x1 = last(stroke_high.x, map.first_x, map.width);
        const int z0 = first(stroke_low.y, map.first_z);
        const int z1 = last(stroke_high.y, map.first_z, map.depth);
        const std::vector<float> before = stroke.kind == LandStroke::Kind::Smooth ? map.heights : std::vector<float>();
        const int reach = std::max(1, static_cast<int>(std::lround(SmoothReach(stroke) / spacing)));
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                const glm::vec2 place(static_cast<float>(map.first_x + x) * spacing, static_cast<float>(map.first_z + z) * spacing);
                const float weight = stroke.GetWeight(place);
                if (weight <= 0.0f) {
                    continue;
                }
                float& height = map.heights[static_cast<size_t>(z) * static_cast<size_t>(map.width) + static_cast<size_t>(x)];
                if (stroke.kind == LandStroke::Kind::Raise) {
                    height += stroke.strength * weight;
                } else if (stroke.kind == LandStroke::Kind::Flatten) {
                    height += (stroke.height - height) * stroke.strength * weight;
                } else {
                    // The average of points around, at half and at the whole reach.
                    float sum = 0.0f;
                    int count = 0;
                    for (const int step : {reach, (reach + 1) / 2}) {
                        for (int dz = -1; dz <= 1; ++dz) {
                            for (int dx = -1; dx <= 1; ++dx) {
                                const int px = std::clamp(x + dx * step, 0, map.width - 1);
                                const int pz = std::clamp(z + dz * step, 0, map.depth - 1);
                                sum += before[static_cast<size_t>(pz) * static_cast<size_t>(map.width) + static_cast<size_t>(px)];
                                ++count;
                            }
                        }
                    }
                    height += (sum / static_cast<float>(count) - height) * stroke.strength * weight;
                }
            }
        }
    }
}

} // namespace

struct LandWithStrokes::Impl {
    LandSource& base;
    std::vector<GroundLayer> layers;
    LandInfo info;
    HeightMap base_floor;
    size_t kept_count = 32;
    mutable std::mutex mutex;  // over the two below and the strokes
    LandStrokes strokes;
    std::uint64_t version = 0;
    std::map<PatchCoord, std::shared_ptr<const LandPatch>> kept;
    std::deque<PatchCoord> order;

    explicit Impl(LandSource& source) : base(source) {}

    LandStrokes Strokes(std::uint64_t* at = nullptr) const {
        std::lock_guard<std::mutex> lock(mutex);
        if (at != nullptr) {
            *at = version;
        }
        return strokes;
    }

    // The rectangle a patch's maps cover.
    void PatchBounds(PatchCoord patch, glm::vec2& low, glm::vec2& high) const {
        const float size = static_cast<float>(info.grid.patch_size);
        const float margin = kLandPatchMargin + std::max(info.spacing, info.map_spacing);
        low = glm::vec2(static_cast<float>(patch.x), static_cast<float>(patch.z)) * size - glm::vec2(margin);
        high = glm::vec2(static_cast<float>(patch.x + 1), static_cast<float>(patch.z + 1)) * size + glm::vec2(margin);
    }

    // The patches a stroke changes the maps of.
    void AddTouched(const LandStroke& stroke, std::set<PatchCoord>& patches) const {
        glm::vec2 low;
        glm::vec2 high;
        stroke.GetBounds(low, high);
        const float size = static_cast<float>(info.grid.patch_size);
        // What smooth strokes read of their surroundings makes them reach farther.
        const float margin = kLandPatchMargin + std::max(info.spacing, info.map_spacing) + (stroke.IsHeight() ? 16.0f : 0.0f);
        const int x0 = std::max(0, static_cast<int>(std::floor((low.x - margin) / size)));
        const int z0 = std::max(0, static_cast<int>(std::floor((low.y - margin) / size)));
        const int x1 = std::min(info.grid.patch_count_x - 1, static_cast<int>(std::floor((high.x + margin) / size)));
        const int z1 = std::min(info.grid.patch_count_z - 1, static_cast<int>(std::floor((high.y + margin) / size)));
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                patches.insert({x, z});
            }
        }
    }

    std::shared_ptr<const LandPatch> Make(PatchCoord coord, const LandStrokes& all) {
        const std::shared_ptr<const LandPatch> original = base.GetPatch(coord);
        glm::vec2 low;
        glm::vec2 high;
        PatchBounds(coord, low, high);
        LandStrokes heights;
        LandStrokes grounds;
        float widen = 0.0f;
        for (const std::shared_ptr<const LandStroke>& stroke : all) {
            if (!Overlaps(*stroke, low, high, stroke->IsHeight() ? 16.0f : 0.0f)) {
                continue;
            }
            if (stroke->IsHeight()) {
                heights.push_back(stroke);
                widen += stroke->kind == LandStroke::Kind::Smooth ? SmoothReach(*stroke) : 0.0f;
            } else if (stroke->kind == LandStroke::Kind::Ground) {
                grounds.push_back(stroke);
            }
        }
        if (heights.empty() && grounds.empty()) {
            return original;
        }
        auto made = std::make_shared<LandPatch>(*original);
        if (!heights.empty()) {
            PutOnPatch(heights, std::min(widen, 64.0f), *made);
        }
        for (const std::shared_ptr<const LandStroke>& stroke : grounds) {
            PutGround(*stroke, coord, *made);
        }
        return made;
    }

    // Smooth strokes read beyond the patch's own window, so that neighbors meet: heights of the patches around
    // are taken too.
    void PutOnPatch(const LandStrokes& heights, float widen, LandPatch& patch) {
        HeightMap& own = patch.maps.height;
        if (widen <= 0.0f) {
            PutHeights(heights, own);
            return;
        }
        const int more = static_cast<int>(std::ceil(widen / own.spacing));
        const int land_x = static_cast<int>(std::lround(info.size_x / info.spacing)) + 1;
        const int land_z = static_cast<int>(std::lround(info.size_z / info.spacing)) + 1;
        HeightMap large;
        large.spacing = own.spacing;
        large.first_x = std::max(0, own.first_x - more);
        large.first_z = std::max(0, own.first_z - more);
        large.width = std::min(land_x, own.first_x + own.width + more) - large.first_x;
        large.depth = std::min(land_z, own.first_z + own.depth + more) - large.first_z;
        large.heights.resize(static_cast<size_t>(large.width) * static_cast<size_t>(large.depth));
        const int points = std::max(1, static_cast<int>(std::lround(info.grid.patch_size / static_cast<double>(info.spacing))));
        std::map<PatchCoord, std::shared_ptr<const LandPatch>> around;
        for (int z = 0; z < large.depth; ++z) {
            for (int x = 0; x < large.width; ++x) {
                const int px = large.first_x + x;
                const int pz = large.first_z + z;
                const PatchCoord coord{std::min(px / points, info.grid.patch_count_x - 1), std::min(pz / points, info.grid.patch_count_z - 1)};
                std::shared_ptr<const LandPatch>& source = around[coord];
                if (source == nullptr) {
                    source = base.GetPatch(coord);
                }
                const HeightMap& map = source->maps.height;
                const int ix = std::clamp(px - map.first_x, 0, map.width - 1);
                const int iz = std::clamp(pz - map.first_z, 0, map.depth - 1);
                large.heights[static_cast<size_t>(z) * static_cast<size_t>(large.width) + static_cast<size_t>(x)] =
                    map.heights[static_cast<size_t>(iz) * static_cast<size_t>(map.width) + static_cast<size_t>(ix)];
            }
        }
        PutHeights(heights, large);
        for (int z = 0; z < own.depth; ++z) {
            for (int x = 0; x < own.width; ++x) {
                const int lx = own.first_x + x - large.first_x;
                const int lz = own.first_z + z - large.first_z;
                own.heights[static_cast<size_t>(z) * static_cast<size_t>(own.width) + static_cast<size_t>(x)] =
                    large.heights[static_cast<size_t>(lz) * static_cast<size_t>(large.width) + static_cast<size_t>(lx)];
            }
        }
    }

    void PutGround(const LandStroke& stroke, PatchCoord coord, LandPatch& patch) const {
        size_t layer = 0;
        while (layer < layers.size() && layers[layer].texture != stroke.what) {
            ++layer;
        }
        if (layer >= layers.size() || layer >= 8 || patch.weights[layer / 4].pixels.empty()) {
            return;  // a layer the level no longer has
        }
        for (int image_index = 0; image_index < 2; ++image_index) {
            Image& image = patch.weights[image_index];
            if (image.pixels.empty() || image.width < 2) {
                continue;
            }
            const float step = static_cast<float>(info.grid.patch_size) / static_cast<float>(image.width - 1);
            const glm::vec2 corner(static_cast<float>(coord.x) * static_cast<float>(info.grid.patch_size), static_cast<float>(coord.z) * static_cast<float>(info.grid.patch_size));
            for (int z = 0; z < image.height; ++z) {
                for (int x = 0; x < image.width; ++x) {
                    const float weight = stroke.strength * stroke.GetWeight(corner + glm::vec2(static_cast<float>(x), static_cast<float>(z)) * step);
                    if (weight <= 0.0f) {
                        continue;
                    }
                    std::uint8_t* pixel = &image.pixels[(static_cast<size_t>(z) * static_cast<size_t>(image.width) + static_cast<size_t>(x)) * 4];
                    for (int channel = 0; channel < 4; ++channel) {
                        const bool is_layer = static_cast<size_t>(image_index * 4 + channel) == layer;
                        const float value = static_cast<float>(pixel[channel]) * (1.0f - weight) + (is_layer ? 255.0f * weight : 0.0f);
                        pixel[channel] = static_cast<std::uint8_t>(glm::clamp(value + 0.5f, 0.0f, 255.0f));
                    }
                }
            }
        }
    }

    // As low as lowering strokes may have made the land anywhere near a point.
    void MakeFloor(const LandStrokes& all) {
        info.occlusion_floor = base_floor;
        HeightMap& floor = info.occlusion_floor;
        for (const std::shared_ptr<const LandStroke>& shared : all) {
            const LandStroke& stroke = *shared;
            if (!stroke.IsHeight() || (stroke.kind == LandStroke::Kind::Raise && stroke.strength >= 0.0f)) {
                continue;
            }
            for (int z = 0; z < floor.depth; ++z) {
                for (int x = 0; x < floor.width; ++x) {
                    const glm::vec2 place = glm::vec2(static_cast<float>(x), static_cast<float>(z)) * floor.spacing;
                    glm::vec2 low;
                    glm::vec2 high;
                    stroke.GetBounds(low, high);
                    if (place.x < low.x - floor.spacing || place.x > high.x + floor.spacing || place.y < low.y - floor.spacing || place.y > high.y + floor.spacing) {
                        continue;
                    }
                    float& height = floor.heights[static_cast<size_t>(z) * static_cast<size_t>(floor.width) + static_cast<size_t>(x)];
                    if (stroke.kind == LandStroke::Kind::Raise) {
                        height += stroke.strength;
                    } else if (stroke.kind == LandStroke::Kind::Flatten) {
                        height = std::min(height, stroke.height);
                    }  // smoothing stays above the lowest point around, which the floor is already
                }
            }
        }
    }
};

LandWithStrokes::LandWithStrokes(LandSource& base, const std::vector<GroundLayer>& layers, LandStrokes strokes, int kept_patches)
    : impl_(std::make_unique<Impl>(base)) {
    impl_->layers = layers;
    impl_->info = base.GetInfo();
    impl_->base_floor = impl_->info.occlusion_floor;
    impl_->kept_count = static_cast<size_t>(std::max(kept_patches, 1));
    impl_->strokes = std::move(strokes);
    if (!impl_->strokes.empty()) {
        PutHeights(impl_->strokes, impl_->info.background);
        impl_->MakeFloor(impl_->strokes);
    }
}

LandWithStrokes::~LandWithStrokes() = default;

std::set<PatchCoord> LandWithStrokes::SetStrokes(const LandStrokes& strokes) {
    Impl& impl = *impl_;
    std::set<PatchCoord> changed;
    const LandStrokes old = impl.Strokes();
    // Those before the first difference are the same; a later one acts on what the ones before it made.
    size_t same = 0;
    while (same < old.size() && same < strokes.size() && old[same] == strokes[same]) {
        ++same;
    }
    for (size_t i = same; i < old.size(); ++i) {
        impl.AddTouched(*old[i], changed);
    }
    for (size_t i = same; i < strokes.size(); ++i) {
        impl.AddTouched(*strokes[i], changed);
    }
    {
        std::lock_guard<std::mutex> lock(impl.mutex);
        impl.strokes = strokes;
        ++impl.version;
        for (const PatchCoord patch : changed) {
            impl.kept.erase(patch);
        }
        impl.order.erase(std::remove_if(impl.order.begin(), impl.order.end(), [&](PatchCoord patch) { return changed.count(patch) != 0; }), impl.order.end());
    }
    impl.MakeFloor(strokes);
    return changed;
}

LandStrokes LandWithStrokes::GetStrokes() const {
    return impl_->Strokes();
}

const LandInfo& LandWithStrokes::GetInfo() const {
    return impl_->info;
}

std::shared_ptr<const LandPatch> LandWithStrokes::GetPatch(PatchCoord patch) {
    Impl& impl = *impl_;
    if (std::shared_ptr<const LandPatch> kept = FindPatch(patch)) {
        return kept;
    }
    for (;;) {
        std::uint64_t version = 0;
        const LandStrokes strokes = impl.Strokes(&version);
        std::shared_ptr<const LandPatch> made = impl.Make(patch, strokes);
        std::lock_guard<std::mutex> lock(impl.mutex);
        if (impl.version != version) {
            continue;  // strokes were exchanged meanwhile
        }
        if (impl.kept.emplace(patch, made).second) {
            impl.order.push_back(patch);
            while (impl.order.size() > impl.kept_count) {
                impl.kept.erase(impl.order.front());
                impl.order.pop_front();
            }
        }
        return made;
    }
}

std::shared_ptr<const LandPatch> LandWithStrokes::FindPatch(PatchCoord patch) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto found = impl_->kept.find(patch);
    return found != impl_->kept.end() ? found->second : nullptr;
}

float LandWithStrokes::GetKeptShare(glm::vec2 place, const std::string& kind) const {
    float share = 1.0f;
    for (const std::shared_ptr<const LandStroke>& stroke : impl_->Strokes()) {
        if (stroke->kind == LandStroke::Kind::Clear && (stroke->what.empty() || stroke->what == kind)) {
            share *= 1.0f - stroke->strength * stroke->GetWeight(place);
        }
    }
    return share;
}

float LandWithStrokes::GetAddedShare(glm::vec2 place, const std::string& kind) const {
    float share = 0.0f;
    for (const std::shared_ptr<const LandStroke>& stroke : impl_->Strokes()) {
        if (stroke->kind == LandStroke::Kind::Clear && (stroke->what.empty() || stroke->what == kind)) {
            share *= 1.0f - stroke->strength * stroke->GetWeight(place);
        } else if (stroke->kind == LandStroke::Kind::Plant && stroke->what == kind) {
            share = std::max(share, stroke->strength * stroke->GetWeight(place));
        }
    }
    return share;
}

} // namespace poligon

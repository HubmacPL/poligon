// Strokes painted on a level's land: as text, and put over its patches.
#include "poligon/world/land_strokes.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <deque>
#include <fstream>
#include <iterator>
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

// How much of the way a held stroke has gone after some seconds: fast at first, never all of it.
float HeldShare(const LandStroke& stroke, float seconds) {
    return 1.0f - std::exp(-4.0f * stroke.strength * seconds);
}

// How far around a smooth stroke's place heights are averaged.
float SmoothReach(const LandStroke& stroke) {
    return glm::clamp(stroke.radius * 0.25f, 2.0f, 16.0f);
}

} // namespace

float LandStroke::GetFade(float share) const {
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

float LandStroke::GetShare(glm::vec2 place) const {
    return IsHeld() ? HeldShare(*this, GetWeight(place)) : strength * GetWeight(place);
}

float LandStroke::GetWeight(glm::vec2 place) const {
    if (points.empty() || radius <= 0.0f) {
        return 0.0f;
    }
    if (IsHeld()) {
        float seconds = 0.0f;
        for (size_t i = 0; i < points.size(); ++i) {
            const glm::vec2 away = place - points[i];
            const float square = glm::dot(away, away);
            if (square < radius * radius) {
                seconds += amounts[i] * GetFade(std::sqrt(square) / radius);
            }
        }
        return seconds;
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
    return GetFade(std::sqrt(nearest) / radius);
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
    if (!stroke.amounts.empty() && stroke.amounts.size() != stroke.points.size()) {
        return "amounts are one for each point, or none";
    }
    for (const float amount : stroke.amounts) {
        if (!finite(amount) || amount < 0.0f || amount > 10000.0f) {
            return "an amount is seconds, 0 to 10000";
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
        if (word == "amounts") {
            open->amounts.insert(open->amounts.end(), values.begin(), values.end());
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
        for (size_t i = 0; i < stroke.amounts.size(); i += 8) {
            text += "amounts";
            for (size_t k = i; k < std::min(i + 8, stroke.amounts.size()); ++k) {
                text += " " + FormatNumber(stroke.amounts[k]);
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

// The points of the map a circle around a place (or a rectangle) reaches, within first to last.
struct PointRange {
    int x0;
    int z0;
    int x1;
    int z1;
};

PointRange MakeRange(glm::vec2 low, glm::vec2 high, float spacing, int first_x, int first_z, int last_x, int last_z) {
    return {std::max(first_x, static_cast<int>(std::floor(low.x / spacing))), std::max(first_z, static_cast<int>(std::floor(low.y / spacing))),
            std::min(last_x, static_cast<int>(std::ceil(high.x / spacing))), std::min(last_z, static_cast<int>(std::ceil(high.y / spacing)))};
}

// The average of points around, at half and at the whole reach.
template <typename Get>
float AverageAround(int x, int z, int reach, const Get& get) {
    float sum = 0.0f;
    int count = 0;
    for (const int step : {reach, (reach + 1) / 2}) {
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                sum += get(x + dx * step, z + dz * step);
                ++count;
            }
        }
    }
    return sum / static_cast<float>(count);
}

// One held point. New heights are worked out from those before, so smoothing does not depend on the order.
template <typename Get, typename Set>
void ApplyDab(const LandStroke& stroke, glm::vec2 point, float seconds, float spacing, PointRange range, const Get& get, const Set& set) {
    const PointRange own = MakeRange(point - glm::vec2(stroke.radius), point + glm::vec2(stroke.radius), spacing, range.x0, range.z0, range.x1, range.z1);
    if (own.x1 < own.x0 || own.z1 < own.z0) {
        return;
    }
    const int reach = std::max(1, static_cast<int>(std::lround(SmoothReach(stroke) / spacing)));
    const int columns = own.x1 - own.x0 + 1;
    std::vector<float> made(stroke.kind == LandStroke::Kind::Smooth ? static_cast<size_t>(columns) * static_cast<size_t>(own.z1 - own.z0 + 1) : 0);
    for (int z = own.z0; z <= own.z1; ++z) {
        for (int x = own.x0; x <= own.x1; ++x) {
            const glm::vec2 away = glm::vec2(static_cast<float>(x), static_cast<float>(z)) * spacing - point;
            const float square = glm::dot(away, away);
            const float held = square < stroke.radius * stroke.radius ? seconds * stroke.GetFade(std::sqrt(square) / stroke.radius) : 0.0f;
            if (stroke.kind == LandStroke::Kind::Smooth) {
                const float before = get(x, z);
                made[static_cast<size_t>(z - own.z0) * static_cast<size_t>(columns) + static_cast<size_t>(x - own.x0)] =
                    held > 0.0f ? before + (AverageAround(x, z, reach, get) - before) * HeldShare(stroke, held) : before;
            } else if (held > 0.0f) {
                const float before = get(x, z);
                set(x, z, stroke.kind == LandStroke::Kind::Raise ? before + stroke.strength * held : before + (stroke.height - before) * HeldShare(stroke, held));
            }
        }
    }
    if (stroke.kind == LandStroke::Kind::Smooth) {
        for (int z = own.z0; z <= own.z1; ++z) {
            for (int x = own.x0; x <= own.x1; ++x) {
                set(x, z, made[static_cast<size_t>(z - own.z0) * static_cast<size_t>(columns) + static_cast<size_t>(x - own.x0)]);
            }
        }
    }
}

// A whole stroke over a range of the map's points.
template <typename Get, typename Set>
void ApplyStroke(const LandStroke& stroke, float spacing, PointRange range, const Get& get, const Set& set) {
    if (stroke.IsHeld()) {
        for (size_t i = 0; i < stroke.points.size(); ++i) {
            ApplyDab(stroke, stroke.points[i], stroke.amounts[i], spacing, range, get, set);
        }
        return;
    }
    glm::vec2 low;
    glm::vec2 high;
    stroke.GetBounds(low, high);
    const PointRange own = MakeRange(low, high, spacing, range.x0, range.z0, range.x1, range.z1);
    if (own.x1 < own.x0 || own.z1 < own.z0) {
        return;
    }
    const int reach = std::max(1, static_cast<int>(std::lround(SmoothReach(stroke) / spacing)));
    const int columns = own.x1 - own.x0 + 1;
    const bool smooth = stroke.kind == LandStroke::Kind::Smooth;
    std::vector<float> made(static_cast<size_t>(columns) * static_cast<size_t>(own.z1 - own.z0 + 1));
    for (int z = own.z0; z <= own.z1; ++z) {
        for (int x = own.x0; x <= own.x1; ++x) {
            const float weight = stroke.GetWeight(glm::vec2(static_cast<float>(x), static_cast<float>(z)) * spacing);
            float height = get(x, z);
            if (weight > 0.0f) {
                height += stroke.kind == LandStroke::Kind::Raise ? stroke.strength * weight
                                                                 : ((smooth ? AverageAround(x, z, reach, get) : stroke.height) - height) * stroke.strength * weight;
            }
            made[static_cast<size_t>(z - own.z0) * static_cast<size_t>(columns) + static_cast<size_t>(x - own.x0)] = height;
        }
    }
    for (int z = own.z0; z <= own.z1; ++z) {
        for (int x = own.x0; x <= own.x1; ++x) {
            set(x, z, made[static_cast<size_t>(z - own.z0) * static_cast<size_t>(columns) + static_cast<size_t>(x - own.x0)]);
        }
    }
}

// Over one map of heights, a window of the land's points.
void PutHeights(const LandStroke& stroke, HeightMap& map) {
    const PointRange range{map.first_x, map.first_z, map.first_x + map.width - 1, map.first_z + map.depth - 1};
    const auto at = [&map](int x, int z) -> float& {
        const int ix = std::clamp(x - map.first_x, 0, map.width - 1);
        const int iz = std::clamp(z - map.first_z, 0, map.depth - 1);
        return map.heights[static_cast<size_t>(iz) * static_cast<size_t>(map.width) + static_cast<size_t>(ix)];
    };
    ApplyStroke(stroke, map.spacing, range, at, [&at](int x, int z, float height) { at(x, z) = height; });
}

} // namespace

void PutLandDab(const LandStroke& stroke, glm::vec2 point, float seconds, float spacing, int x0, int z0, int x1, int z1,
                const std::function<float(int x, int z)>& get, const std::function<void(int x, int z, float height)>& set) {
    ApplyDab(stroke, point, seconds, spacing, PointRange{x0, z0, x1, z1}, get, set);
}

void PutLandStrokes(const LandStrokes& strokes, HeightMap& map) {
    for (const std::shared_ptr<const LandStroke>& stroke : strokes) {
        if (stroke->IsHeight()) {
            PutHeights(*stroke, map);
        }
    }
}

struct LandWithStrokes::Impl {
    // What patches were before strokes that were only added since: by how many strokes.
    struct Start {
        size_t count = 0;
        std::shared_ptr<const LandPatch> patch;
    };
    using Starts = std::map<PatchCoord, Start>;

    LandSource& base;
    std::vector<GroundLayer> layers;
    LandInfo info;
    HeightMap base_floor;
    size_t kept_count = 32;
    mutable std::mutex mutex;  // over the two below and the strokes
    LandStrokes strokes;
    std::shared_ptr<const LandStrokes> plant_strokes = std::make_shared<LandStrokes>();  // of them, those about plants
    Starts starts;
    std::uint64_t version = 0;
    std::map<PatchCoord, std::shared_ptr<const LandPatch>> kept;
    std::deque<PatchCoord> order;

    explicit Impl(LandSource& source) : base(source) {}

    LandStrokes Strokes(std::uint64_t* at = nullptr, Starts* with_starts = nullptr) const {
        std::lock_guard<std::mutex> lock(mutex);
        if (with_starts != nullptr) {
            *with_starts = starts;
        }
        if (at != nullptr) {
            *at = version;
        }
        return strokes;
    }

    static std::shared_ptr<const LandStrokes> PlantStrokes(const LandStrokes& all) {
        auto made = std::make_shared<LandStrokes>();
        for (const std::shared_ptr<const LandStroke>& stroke : all) {
            if (stroke->kind == LandStroke::Kind::Clear || stroke->kind == LandStroke::Kind::Plant) {
                made->push_back(stroke);
            }
        }
        return made;
    }
    std::shared_ptr<const LandStrokes> GetPlantStrokes() const {
        std::lock_guard<std::mutex> lock(mutex);
        return plant_strokes;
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

    bool Touches(const LandStroke& stroke, PatchCoord coord) const {
        glm::vec2 low;
        glm::vec2 high;
        PatchBounds(coord, low, high);
        return Overlaps(stroke, low, high, stroke.IsHeight() ? 16.0f : 0.0f);
    }

    // A patch with the strokes over it, and with it those that smoothing ties it to: what is smoothed reads
    // across their borders, so they are made together, stroke by stroke.
    std::map<PatchCoord, std::shared_ptr<const LandPatch>> Make(PatchCoord coord, const LandStrokes& all, const Starts& known_starts) {
        const auto known = known_starts.find(coord);
        size_t from = known != known_starts.end() ? known->second.count : 0;
        std::set<PatchCoord> together;
        for (;;) {
            together = {coord};
            for (bool more = true; more;) {
                more = false;
                for (size_t i = from; i < all.size(); ++i) {
                    if (all[i]->kind != LandStroke::Kind::Smooth) {
                        continue;
                    }
                    std::set<PatchCoord> touched;
                    AddTouched(*all[i], touched);
                    const bool any = std::any_of(touched.begin(), touched.end(), [&together](PatchCoord one) { return together.count(one) != 0; });
                    if (any) {
                        const size_t before = together.size();
                        together.insert(touched.begin(), touched.end());
                        more = more || together.size() != before;
                    }
                }
            }
            const bool good = from == 0 || std::all_of(together.begin(), together.end(), [&](PatchCoord one) {
                                  const auto found = known_starts.find(one);
                                  return found != known_starts.end() && found->second.count == from;
                              });
            if (good) {
                break;
            }
            from = 0;  // not all of them are known as they were: from the beginning
        }
        std::map<PatchCoord, std::shared_ptr<LandPatch>> work;  // none: as it was
        std::map<PatchCoord, std::shared_ptr<const LandPatch>> made;
        for (const PatchCoord one : together) {
            made[one] = from > 0 ? known_starts.at(one).patch : base.GetPatch(one);
        }
        const auto own = [&](PatchCoord one) -> LandPatch& {
            std::shared_ptr<LandPatch>& copy = work[one];
            if (copy == nullptr) {
                copy = std::make_shared<LandPatch>(*made[one]);
                made[one] = copy;
            }
            return *copy;
        };
        for (size_t i = from; i < all.size(); ++i) {
            const LandStroke& stroke = *all[i];
            if (!stroke.IsHeight() && stroke.kind != LandStroke::Kind::Ground) {
                continue;
            }
            std::vector<PatchCoord> touched;
            for (const PatchCoord one : together) {
                if (Touches(stroke, one)) {
                    touched.push_back(one);
                }
            }
            if (touched.empty()) {
                continue;
            }
            if (stroke.kind == LandStroke::Kind::Ground) {
                for (const PatchCoord one : touched) {
                    PutGround(stroke, one, own(one).weights);
                }
            } else if (stroke.kind != LandStroke::Kind::Smooth) {
                for (const PatchCoord one : touched) {
                    PutHeights(stroke, own(one).maps.height);
                }
            } else {
                std::vector<HeightMap*> maps;
                std::map<PatchCoord, const HeightMap*> read;
                for (const PatchCoord one : touched) {
                    maps.push_back(&own(one).maps.height);
                }
                for (const PatchCoord one : together) {
                    read[one] = &made[one]->maps.height;
                }
                SmoothAcross(stroke, read, maps);
            }
        }
        return made;
    }

    void SmoothAcross(const LandStroke& stroke, const std::map<PatchCoord, const HeightMap*>& read, const std::vector<HeightMap*>& maps) const {
        const int last_x = static_cast<int>(std::lround(info.size_x / info.spacing));
        const int last_z = static_cast<int>(std::lround(info.size_z / info.spacing));
        const int points = std::max(1, static_cast<int>(std::lround(info.grid.patch_size / static_cast<double>(info.spacing))));
        const HeightMap* last = nullptr;
        PatchCoord last_coord{-1, -1};
        const auto get = [&](int px, int pz) {
            const int x = std::clamp(px, 0, last_x);
            const int z = std::clamp(pz, 0, last_z);
            const PatchCoord coord{std::min(x / points, info.grid.patch_count_x - 1), std::min(z / points, info.grid.patch_count_z - 1)};
            if (last == nullptr || !(coord == last_coord)) {
                const auto found = read.find(coord);
                if (found != read.end()) {
                    last = found->second;
                    last_coord = coord;
                } else if (last == nullptr) {
                    last = read.begin()->second;
                    last_coord = read.begin()->first;
                }
            }
            const int ix = std::clamp(x - last->first_x, 0, last->width - 1);
            const int iz = std::clamp(z - last->first_z, 0, last->depth - 1);
            return last->heights[static_cast<size_t>(iz) * static_cast<size_t>(last->width) + static_cast<size_t>(ix)];
        };
        const auto set = [&maps](int x, int z, float height) {
            for (HeightMap* map : maps) {
                const int ix = x - map->first_x;
                const int iz = z - map->first_z;
                if (ix >= 0 && iz >= 0 && ix < map->width && iz < map->depth) {
                    map->heights[static_cast<size_t>(iz) * static_cast<size_t>(map->width) + static_cast<size_t>(ix)] = height;
                }
            }
        };
        ApplyStroke(stroke, info.spacing, PointRange{0, 0, last_x, last_z}, get, set);
    }

    void PutGround(const LandStroke& stroke, PatchCoord coord, Image (&weights)[2]) const {
        size_t layer = 0;
        while (layer < layers.size() && layers[layer].texture != stroke.what) {
            ++layer;
        }
        if (layer >= layers.size() || layer >= 8 || weights[layer / 4].pixels.empty()) {
            return;  // a layer the level no longer has
        }
        for (int image_index = 0; image_index < 2; ++image_index) {
            Image& image = weights[image_index];
            if (image.pixels.empty() || image.width < 2) {
                continue;
            }
            const float step = static_cast<float>(info.grid.patch_size) / static_cast<float>(image.width - 1);
            const glm::vec2 corner(static_cast<float>(coord.x) * static_cast<float>(info.grid.patch_size), static_cast<float>(coord.z) * static_cast<float>(info.grid.patch_size));
            glm::vec2 low;
            glm::vec2 high;
            stroke.GetBounds(low, high);
            const PointRange range = MakeRange(low - corner, high - corner, step, 0, 0, image.width - 1, image.height - 1);
            if (range.x1 < range.x0 || range.z1 < range.z0) {
                continue;
            }
            // Point by point of the stroke, not of the picture: a held one has many.
            const size_t columns = static_cast<size_t>(range.x1 - range.x0 + 1);
            std::vector<float> shares(columns * static_cast<size_t>(range.z1 - range.z0 + 1), 0.0f);
            const auto share_at = [&](int x, int z) -> float& { return shares[static_cast<size_t>(z - range.z0) * columns + static_cast<size_t>(x - range.x0)]; };
            if (stroke.IsHeld()) {
                for (size_t i = 0; i < stroke.points.size(); ++i) {
                    const glm::vec2 middle = stroke.points[i] - corner;
                    const PointRange own = MakeRange(middle - glm::vec2(stroke.radius), middle + glm::vec2(stroke.radius), step, range.x0, range.z0, range.x1, range.z1);
                    for (int z = own.z0; z <= own.z1; ++z) {
                        for (int x = own.x0; x <= own.x1; ++x) {
                            const float away = glm::length(glm::vec2(static_cast<float>(x), static_cast<float>(z)) * step - middle);
                            share_at(x, z) += stroke.amounts[i] * stroke.GetFade(away / stroke.radius);
                        }
                    }
                }
                for (float& share : shares) {
                    share = share > 0.0f ? HeldShare(stroke, share) : 0.0f;
                }
            }
            for (int z = range.z0; z <= range.z1; ++z) {
                for (int x = range.x0; x <= range.x1; ++x) {
                    const float weight = stroke.IsHeld() ? share_at(x, z) : stroke.GetShare(corner + glm::vec2(static_cast<float>(x), static_cast<float>(z)) * step);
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
                        float lowered = stroke.strength;
                        if (stroke.IsHeld()) {
                            // All that is held within reach of the point.
                            float seconds = 0.0f;
                            for (size_t i = 0; i < stroke.points.size(); ++i) {
                                seconds += glm::length(stroke.points[i] - place) < stroke.radius + 1.5f * floor.spacing ? stroke.amounts[i] : 0.0f;
                            }
                            lowered *= seconds;
                        }
                        height += lowered;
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
    impl_->plant_strokes = Impl::PlantStrokes(impl_->strokes);
    if (!impl_->strokes.empty()) {
        for (const std::shared_ptr<const LandStroke>& stroke : impl_->strokes) {
            if (stroke->IsHeight()) {
                PutHeights(*stroke, impl_->info.background);
            }
        }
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
        if (same == old.size()) {
            // Only added to: what is there now is where the changed ones start from.
            for (const PatchCoord patch : changed) {
                const auto there = impl.kept.find(patch);
                if (there != impl.kept.end()) {
                    impl.starts[patch] = {old.size(), there->second};
                }
            }
        }
        for (auto start = impl.starts.begin(); start != impl.starts.end();) {
            start = start->second.count > same || impl.starts.size() > 2 * impl.kept_count ? impl.starts.erase(start) : std::next(start);
        }
        impl.strokes = strokes;
        impl.plant_strokes = impl.PlantStrokes(strokes);
        ++impl.version;
        for (const PatchCoord patch : changed) {
            impl.kept.erase(patch);
        }
        impl.order.erase(std::remove_if(impl.order.begin(), impl.order.end(), [&](PatchCoord patch) { return changed.count(patch) != 0; }), impl.order.end());
    }
    impl.MakeFloor(strokes);
    return changed;
}

void LandWithStrokes::MakeGround(const LandStroke& stroke, PatchCoord patch, Image (&weights)[2]) {
    const std::shared_ptr<const LandPatch> there = GetPatch(patch);
    weights[0] = there->weights[0];
    weights[1] = there->weights[1];
    impl_->PutGround(stroke, patch, weights);
}

std::set<PatchCoord> LandWithStrokes::FindTouched(const LandStroke& stroke) const {
    std::set<PatchCoord> touched;
    impl_->AddTouched(stroke, touched);
    return touched;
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
        Impl::Starts starts;
        const LandStrokes strokes = impl.Strokes(&version, &starts);
        const std::map<PatchCoord, std::shared_ptr<const LandPatch>> made = impl.Make(patch, strokes, starts);
        std::lock_guard<std::mutex> lock(impl.mutex);
        if (impl.version != version) {
            continue;  // strokes were exchanged meanwhile
        }
        for (const auto& [one, its] : made) {
            if (impl.kept.emplace(one, its).second) {
                impl.order.push_back(one);
            }
        }
        while (impl.order.size() > impl.kept_count) {
            impl.kept.erase(impl.order.front());
            impl.order.pop_front();
        }
        return made.at(patch);
    }
}

std::shared_ptr<const LandPatch> LandWithStrokes::FindPatch(PatchCoord patch) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto found = impl_->kept.find(patch);
    return found != impl_->kept.end() ? found->second : nullptr;
}

float LandWithStrokes::GetKeptShare(glm::vec2 place, const std::string& kind) const {
    float share = 1.0f;
    const std::shared_ptr<const LandStrokes> strokes = impl_->GetPlantStrokes();
    for (const std::shared_ptr<const LandStroke>& stroke : *strokes) {
        if (stroke->kind == LandStroke::Kind::Clear && (stroke->what.empty() || stroke->what == kind)) {
            share *= 1.0f - stroke->GetShare(place);
        }
    }
    return share;
}

float LandWithStrokes::GetAddedShare(glm::vec2 place, const std::string& kind) const {
    float share = 0.0f;
    const std::shared_ptr<const LandStrokes> strokes = impl_->GetPlantStrokes();
    for (const std::shared_ptr<const LandStroke>& stroke : *strokes) {
        if (stroke->kind == LandStroke::Kind::Clear && (stroke->what.empty() || stroke->what == kind)) {
            share *= 1.0f - stroke->GetShare(place);
        } else if (stroke->kind == LandStroke::Kind::Plant && stroke->what == kind) {
            share = std::max(share, stroke->GetShare(place));
        }
    }
    return share;
}

} // namespace poligon

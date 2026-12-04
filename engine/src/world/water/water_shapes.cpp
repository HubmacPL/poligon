// Lakes as shapes in a text file (poligon/world/water_shapes.h). Game side: the cooked land's description is checked
// against them.
#include "poligon/world/water_shapes.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <cstdlib>
#include <sstream>

#include "poligon/core/binary_io.h"

namespace poligon {

namespace {

// As short as reads back exactly.
std::string FormatNumber(float value) {
    char text[40] = {};
    for (const int digits : {6, 7, 8, 9}) {
        std::snprintf(text, sizeof(text), "%.*g", digits, static_cast<double>(value));
        if (std::strtof(text, nullptr) == value) {
            break;
        }
    }
    return text;
}

} // namespace

bool ParseWaterShapes(const std::string& text, std::vector<WaterShape>& shapes, std::string& error) {
    std::vector<WaterShape> parsed;
    std::istringstream stream(text);
    std::string line;
    int line_number = 0;
    bool header_seen = false;
    const auto fail = [&](const std::string& what) {
        error = "line " + std::to_string(line_number) + ": " + what;
        return false;
    };
    const auto finish = [&]() {
        if (!parsed.empty() && parsed.back().kind == WaterKind::Lake && parsed.back().points.size() < 3) {
            return fail("a body of water needs at least three points");
        }
        if (!parsed.empty() && parsed.back().kind == WaterKind::River && parsed.back().points.size() < 2) {
            return fail("a river needs at least two points, its source first");
        }
        return true;
    };
    while (std::getline(stream, line)) {
        ++line_number;
        const size_t hash = line.find('#');
        if (hash != std::string::npos) {
            line.resize(hash);
        }
        std::istringstream words(line);
        std::string key;
        if (!(words >> key)) {
            continue;
        }
        std::vector<std::string> values;
        for (std::string word; words >> word;) {
            values.push_back(word);
        }
        if (!header_seen) {
            if (key != "poligon-water" || values.size() != 1 || values[0] != "1") {
                return fail("the file must start with \"poligon-water 1\"");
            }
            header_seen = true;
            continue;
        }
        char* end = nullptr;
        if (key == "water") {
            if (!finish()) {
                return false;
            }
            WaterShape shape;
            if (values.size() == 1) {
                shape.level = std::strtof(values[0].c_str(), &end);
                if (*end != '\0' || !std::isfinite(shape.level)) {
                    return fail("\"water\" takes nothing or its level in meters");
                }
                shape.has_level = true;
            } else if (!values.empty()) {
                return fail("\"water\" takes nothing or its level in meters");
            }
            parsed.push_back(shape);
        } else if (key == "river") {
            if (!finish()) {
                return false;
            }
            if (!values.empty()) {
                return fail("\"river\" takes nothing: its points give widths and levels");
            }
            WaterShape shape;
            shape.kind = WaterKind::River;
            parsed.push_back(shape);
        } else if (key == "level") {
            if (parsed.empty() || parsed.back().kind != WaterKind::River || parsed.back().points.empty()) {
                return fail("\"level\" follows a point of a river (a lake's level is \"water LEVEL\")");
            }
            const std::string& given = values.size() == 1 ? values[0] : key;
            const float value = std::strtof(given.c_str(), &end);
            if (values.size() != 1 || end == nullptr || *end != '\0' || !std::isfinite(value)) {
                return fail("\"level\" takes meters");
            }
            parsed.back().levels.back() = value;
        } else if (key == "bank" || key == "bank_slope") {
            if (parsed.empty()) {
                return fail("\"" + key + "\" before any \"water\" or \"river\"");
            }
            const std::string& given = values.size() == 1 ? values[0] : key;
            const float value = std::strtof(given.c_str(), &end);
            if (values.size() != 1 || end == nullptr || *end != '\0' || !std::isfinite(value) || value < 0.0f || (key == "bank_slope" && !(value > 0.0f))) {
                return fail("\"" + key + "\" takes " + (key == "bank" ? std::string("meters, 0 or more") : std::string("meters across per meter down, above zero")));
            }
            (key == "bank" ? parsed.back().has_bank : parsed.back().has_bank_slope) = true;
            (key == "bank" ? parsed.back().bank : parsed.back().bank_slope) = value;
        } else if (key == "depth" || key == "shore") {
            if (parsed.empty()) {
                return fail("\"" + key + "\" before any \"water\"");
            }
            const std::string& given = values.size() == 1 ? values[0] : key;  // a word that is no number
            const float value = std::strtof(given.c_str(), &end);
            if (values.size() != 1 || end == nullptr || *end != '\0' || !std::isfinite(value) || value < 0.0f || (key == "depth" && !(value > 0.0f))) {
                return fail("\"" + key + "\" takes meters" + (key == "depth" ? std::string(" above zero") : std::string(", 0 or more")));
            }
            (key == "depth" ? parsed.back().has_depth : parsed.back().has_shore) = true;
            (key == "depth" ? parsed.back().depth : parsed.back().shore) = value;
        } else if (key == "bed") {
            if (parsed.empty()) {
                return fail("\"bed\" before any \"water\"");
            }
            if (values.size() != 1 || !FindWaterBed(values[0], parsed.back().bed) || parsed.back().bed == WaterBed::Default) {
                return fail("\"bed\" is dish, natural or channel");
            }
        } else if (key == "point") {
            if (parsed.empty()) {
                return fail("\"point\" before any \"water\"");
            }
            WaterShape& shape = parsed.back();
            const bool river = shape.kind == WaterKind::River;
            float numbers[3] = {0.0f, 0.0f, 0.0f};
            bool good = values.size() == (river ? 3u : 2u);
            for (size_t i = 0; good && i < values.size(); ++i) {
                numbers[i] = std::strtof(values[i].c_str(), &end);
                good = end != nullptr && *end == '\0' && std::isfinite(numbers[i]);
            }
            if (!good || (river && !(numbers[2] > 0.0f))) {
                return fail(river ? "a river's \"point\" takes x and z in meters and the width of its water there, above zero"
                                  : "\"point\" takes x and z in meters");
            }
            shape.points.emplace_back(numbers[0], numbers[1]);
            if (river) {
                shape.widths.push_back(numbers[2]);
                shape.levels.push_back(std::numeric_limits<float>::quiet_NaN());
            }
        } else {
            return fail("unknown word \"" + key + "\"");
        }
    }
    if (!header_seen) {
        error = "the file is empty";
        return false;
    }
    if (!finish()) {
        return false;
    }
    shapes = std::move(parsed);
    return true;
}

const char* GetWaterBedName(WaterBed bed) {
    return bed == WaterBed::Dish ? "dish" : bed == WaterBed::Natural ? "natural" : bed == WaterBed::Channel ? "channel" : "default";
}

bool FindWaterBed(const std::string& name, WaterBed& bed) {
    for (const WaterBed each : {WaterBed::Default, WaterBed::Dish, WaterBed::Natural, WaterBed::Channel}) {
        if (name == GetWaterBedName(each)) {
            bed = each;
            return true;
        }
    }
    return false;
}

std::string WriteWaterShapes(const std::vector<WaterShape>& shapes) {
    std::string text = "poligon-water 1\n";
    for (const WaterShape& shape : shapes) {
        const bool river = shape.kind == WaterKind::River;
        text += river ? std::string("river\n") : shape.has_level ? "water " + FormatNumber(shape.level) + "\n" : std::string("water\n");
        if (shape.has_depth) {
            text += "depth " + FormatNumber(shape.depth) + "\n";
        }
        if (shape.has_shore) {
            text += "shore " + FormatNumber(shape.shore) + "\n";
        }
        if (shape.has_bank) {
            text += "bank " + FormatNumber(shape.bank) + "\n";
        }
        if (shape.has_bank_slope) {
            text += "bank_slope " + FormatNumber(shape.bank_slope) + "\n";
        }
        if (shape.bed != WaterBed::Default) {
            text += std::string("bed ") + GetWaterBedName(shape.bed) + "\n";
        }
        for (size_t i = 0; i < shape.points.size(); ++i) {
            text += "point " + FormatNumber(shape.points[i].x) + " " + FormatNumber(shape.points[i].y);
            text += river && i < shape.widths.size() ? " " + FormatNumber(shape.widths[i]) + "\n" : std::string("\n");
            if (river && i < shape.levels.size() && !std::isnan(shape.levels[i])) {
                text += "level " + FormatNumber(shape.levels[i]) + "\n";
            }
        }
    }
    return text;
}

float GetWaterShapeArea(const WaterShape& shape) {
    if (shape.kind == WaterKind::River) {
        double area = 0.0;
        for (size_t i = 1; i < shape.points.size() && i < shape.widths.size(); ++i) {
            area += static_cast<double>(glm::length(shape.points[i] - shape.points[i - 1])) * 0.5 * static_cast<double>(shape.widths[i] + shape.widths[i - 1]);
        }
        return static_cast<float>(area);
    }
    if (shape.points.size() < 3) {
        return 0.0f;
    }
    double twice = 0.0;
    for (size_t a = 0, b = shape.points.size() - 1; a < shape.points.size(); b = a++) {
        twice += static_cast<double>(shape.points[b].x) * static_cast<double>(shape.points[a].y) -
                 static_cast<double>(shape.points[a].x) * static_cast<double>(shape.points[b].y);
    }
    return static_cast<float>(std::fabs(twice) * 0.5);
}

bool LoadWaterShapes(const std::string& path, std::vector<WaterShape>& shapes, std::string& error) {
    std::string text;
    if (!ReadFileText(path, text)) {
        error = "cannot open " + path;
        return false;
    }
    if (!ParseWaterShapes(text, shapes, error)) {
        error = path + ": " + error;
        return false;
    }
    return true;
}

glm::vec2 RiverCurvePoint(const std::vector<glm::vec2>& points, size_t segment, float t) {
    const size_t count = points.size();
    if (count == 0) {
        return glm::vec2(0.0f);
    }
    if (count == 1 || segment + 1 >= count) {
        return points[std::min(segment, count - 1)];
    }
    const glm::vec2 p1 = points[segment];
    const glm::vec2 p2 = points[segment + 1];
    // Past the ends, the curve goes on straight: the point mirrored.
    const glm::vec2 p0 = segment > 0 ? points[segment - 1] : 2.0f * p1 - p2;
    const glm::vec2 p3 = segment + 2 < count ? points[segment + 2] : 2.0f * p2 - p1;
    // Centripetal: knots by the square root of the distance (Barry and Goldman's pyramid).
    const auto knot = [](glm::vec2 a, glm::vec2 b) { return std::max(std::sqrt(glm::length(b - a)), 1e-4f); };
    const float t0 = 0.0f;
    const float t1 = t0 + knot(p0, p1);
    const float t2 = t1 + knot(p1, p2);
    const float t3 = t2 + knot(p2, p3);
    const float u = glm::mix(t1, t2, std::clamp(t, 0.0f, 1.0f));
    const glm::vec2 a1 = (t1 - u) / (t1 - t0) * p0 + (u - t0) / (t1 - t0) * p1;
    const glm::vec2 a2 = (t2 - u) / (t2 - t1) * p1 + (u - t1) / (t2 - t1) * p2;
    const glm::vec2 a3 = (t3 - u) / (t3 - t2) * p2 + (u - t2) / (t3 - t2) * p3;
    const glm::vec2 b1 = (t2 - u) / (t2 - t0) * a1 + (u - t0) / (t2 - t0) * a2;
    const glm::vec2 b2 = (t3 - u) / (t3 - t1) * a2 + (u - t1) / (t3 - t1) * a3;
    return (t2 - u) / (t2 - t1) * b1 + (u - t1) / (t2 - t1) * b2;
}

LandStrokes FindWaterStrokes(const std::vector<WaterShape>& shapes, bool has_mask, const LandStrokes& strokes, float margin) {
    LandStrokes found;
    std::vector<std::pair<glm::vec2, glm::vec2>> boxes;
    for (const WaterShape& shape : shapes) {
        glm::vec2 low(1.0e30f);
        glm::vec2 high(-1.0e30f);
        float widest = 0.0f;
        for (size_t i = 0; i < shape.points.size(); ++i) {
            low = glm::min(low, shape.points[i]);
            high = glm::max(high, shape.points[i]);
            widest = std::max(widest, i < shape.widths.size() ? shape.widths[i] : 0.0f);
        }
        // A river's water and its banks reach beyond its axis.
        const float reach = margin + (shape.kind == WaterKind::River ? 0.5f * widest + kRiverBankReach : 0.0f);
        boxes.emplace_back(low - glm::vec2(reach), high + glm::vec2(reach));
    }
    for (const std::shared_ptr<const LandStroke>& stroke : strokes) {
        if (!stroke->IsHeight()) {
            continue;
        }
        glm::vec2 low;
        glm::vec2 high;
        stroke->GetBounds(low, high);
        bool reaches = has_mask;
        for (size_t i = 0; i < boxes.size() && !reaches; ++i) {
            reaches = low.x <= boxes[i].second.x && high.x >= boxes[i].first.x && low.y <= boxes[i].second.y && high.y >= boxes[i].first.y;
        }
        if (reaches) {
            found.push_back(stroke);
            // Water may reach as far as it did: a bay it dug is water too.
            boxes.emplace_back(low - glm::vec2(margin), high + glm::vec2(margin));
        }
    }
    return found;
}

} // namespace poligon

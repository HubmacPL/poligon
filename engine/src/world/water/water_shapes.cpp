// Lakes as shapes in a text file (poligon/world/water_shapes.h). Game side: the cooked land's description is checked
// against them.
#include "poligon/world/water_shapes.h"

#include <cmath>
#include <cstdio>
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
        if (!parsed.empty() && parsed.back().points.size() < 3) {
            return fail("a body of water needs at least three points");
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
                return fail("\"bed\" is dish or natural");
            }
        } else if (key == "point") {
            if (parsed.empty()) {
                return fail("\"point\" before any \"water\"");
            }
            glm::vec2 point(0.0f);
            if (values.size() != 2 || (point.x = std::strtof(values[0].c_str(), &end), *end != '\0') ||
                (point.y = std::strtof(values[1].c_str(), &end), *end != '\0') || !std::isfinite(point.x + point.y)) {
                return fail("\"point\" takes x and z in meters");
            }
            parsed.back().points.push_back(point);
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
    return bed == WaterBed::Dish ? "dish" : bed == WaterBed::Natural ? "natural" : "default";
}

bool FindWaterBed(const std::string& name, WaterBed& bed) {
    for (const WaterBed each : {WaterBed::Default, WaterBed::Dish, WaterBed::Natural}) {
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
        text += shape.has_level ? "water " + FormatNumber(shape.level) + "\n" : std::string("water\n");
        if (shape.has_depth) {
            text += "depth " + FormatNumber(shape.depth) + "\n";
        }
        if (shape.has_shore) {
            text += "shore " + FormatNumber(shape.shore) + "\n";
        }
        if (shape.bed != WaterBed::Default) {
            text += std::string("bed ") + GetWaterBedName(shape.bed) + "\n";
        }
        for (const glm::vec2& point : shape.points) {
            text += "point " + FormatNumber(point.x) + " " + FormatNumber(point.y) + "\n";
        }
    }
    return text;
}

float GetWaterShapeArea(const WaterShape& shape) {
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

LandStrokes FindWaterStrokes(const std::vector<WaterShape>& shapes, bool has_mask, const LandStrokes& strokes, float margin) {
    LandStrokes found;
    std::vector<std::pair<glm::vec2, glm::vec2>> boxes;
    for (const WaterShape& shape : shapes) {
        glm::vec2 low(1.0e30f);
        glm::vec2 high(-1.0e30f);
        for (const glm::vec2& point : shape.points) {
            low = glm::min(low, point);
            high = glm::max(high, point);
        }
        boxes.emplace_back(low - glm::vec2(margin), high + glm::vec2(margin));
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

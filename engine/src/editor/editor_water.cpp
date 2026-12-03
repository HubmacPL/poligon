// Lakes drawn on the level's land: the commands, and drawing and correcting their outlines in the scene.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

#include <imgui.h>

#include "editor_app.h"
#include "json_writer.h"
#include "poligon/world/land_import.h"

namespace poligon {

namespace {

using R = CommandResult;

CommandParameter Argument(const std::string& name, const std::string& type, const std::string& description, bool required = false,
                          const std::string& initial = "") {
    CommandParameter parameter;
    parameter.name = name;
    parameter.type = type;
    parameter.description = description;
    parameter.required = required;
    parameter.initial = initial;
    return parameter;
}

std::string FormatNumber(float value) {
    char text[40];
    std::snprintf(text, sizeof(text), "%.6g", static_cast<double>(value));
    return text;
}

std::string FormatPoints(const std::vector<glm::vec2>& points) {
    std::string text;
    for (const glm::vec2& point : points) {
        text += (text.empty() ? "" : " ") + FormatNumber(point.x) + " " + FormatNumber(point.y);
    }
    return text;
}

// The lakes as the document has them.
bool ReadLakes(EditorDocument& document, std::vector<WaterShape>& shapes, R& result) {
    shapes.clear();
    std::string error;
    if (!document.GetWaterText().empty() && !ParseWaterShapes(document.GetWaterText(), shapes, error)) {
        result.Fail(document.GetLevel().land.water + ": " + error);
        return false;
    }
    return true;
}

bool StoreLakes(EditorDocument& document, const std::vector<WaterShape>& shapes, R& result) {
    std::string error;
    if (!document.SetWaterText(WriteWaterShapes(shapes), error)) {
        result.Fail(error);
        return false;
    }
    return true;
}

bool ReadPoints(const std::string& text, std::vector<glm::vec2>& points, R& result) {
    std::istringstream stream(text);
    std::vector<float> values;
    for (std::string word; stream >> word;) {
        char* end = nullptr;
        values.push_back(std::strtof(word.c_str(), &end));
        if (*end != '\0' || !std::isfinite(values.back())) {
            result.Fail("\"" + word + "\" is not a number");
            result.error.argument = "points";
            return false;
        }
    }
    if (values.size() % 2 != 0 || values.size() < 6) {
        result.Fail("points are x and z in turn, at least three of them");
        result.error.argument = "points";
        return false;
    }
    points.clear();
    for (size_t i = 0; i < values.size(); i += 2) {
        points.emplace_back(values[i], values[i + 1]);
    }
    return true;
}

// The lake an argument names.
bool FindLake(const CommandCall& call, const std::vector<WaterShape>& shapes, size_t& lake, R& result) {
    const double number = call.GetNumber("lake", -1.0);
    if (number < 0.0 || number != std::floor(number) || number >= static_cast<double>(shapes.size())) {
        result.Fail("there is no lake " + call.Get("lake") + " (water.lakes: " + std::to_string(shapes.size()) + ")");
        result.error.argument = "lake";
        return false;
    }
    lake = static_cast<size_t>(number);
    return true;
}

// A point of a lake an argument names.
bool FindPoint(const CommandCall& call, const char* argument, const WaterShape& shape, size_t& point, R& result) {
    const double number = call.GetNumber(argument, -1.0);
    if (number < 0.0 || number != std::floor(number) || number >= static_cast<double>(shape.points.size())) {
        result.Fail("the lake has no point " + call.Get(argument) + " (it has " + std::to_string(shape.points.size()) + ")");
        result.error.argument = argument;
        return false;
    }
    point = static_cast<size_t>(number);
    return true;
}

// level, depth, shore and bed of a call; an empty value takes one away (the land's, or the level from the shore).
bool SetLakeSettings(const CommandCall& call, WaterShape& shape, R& result) {
    for (const char* name : {"level", "depth", "shore"}) {
        if (!call.Has(name)) {
            continue;
        }
        bool& has = std::string(name) == "level" ? shape.has_level : std::string(name) == "depth" ? shape.has_depth : shape.has_shore;
        float& value = std::string(name) == "level" ? shape.level : std::string(name) == "depth" ? shape.depth : shape.shore;
        const std::string text = call.Get(name);
        if (text.empty()) {
            has = false;
            continue;
        }
        char* end = nullptr;
        const float number = std::strtof(text.c_str(), &end);
        const bool good = *end == '\0' && std::isfinite(number) && (std::string(name) == "level" || number >= 0.0f) && (std::string(name) != "depth" || number > 0.0f);
        if (!good) {
            result.Fail(std::string(name) + " is meters" + (std::string(name) == "depth" ? " above zero" : std::string(name) == "shore" ? ", 0 or more" : ""));
            result.error.argument = name;
            return false;
        }
        has = true;
        value = number;
    }
    if (call.Has("bed") && !FindWaterBed(call.Get("bed"), shape.bed)) {
        result.Fail("a bed is default (the land's), dish or natural", {"default", "dish", "natural"});
        result.error.argument = "bed";
        return false;
    }
    return true;
}

} // namespace

void EditorApp::AddWaterCommands() {
    const CommandParameter lake = Argument("lake", "integer", "its number from water.lakes", true);
    const CommandParameter level = Argument("level", "number", "meters; empty: the lowest ground on its shore", false, "as it is");
    const CommandParameter depth = Argument("depth", "number", "meters in the middle; empty: the land's (land.water_depth)", false, "as it is");
    const CommandParameter shore = Argument("shore", "number", "meters: a dish deepens over them, a natural bed's shallow shelf; empty: the land's (land.water_shore)", false,
                                            "as it is");
    CommandParameter bed = Argument("bed", "text", "dish, natural, or default (the land's, land.water_bed)", false, "as it is");
    bed.choices = {"default", "dish", "natural"};
    commands_.Add({"water.lakes", "Lakes", "The lakes drawn on the land, as their file's text, and the water the land has now (after land.build).", CommandKind::Query, {}, "",
                   [this](CommandCall&, R& result) {
                       std::vector<WaterShape> shapes;
                       if (!ReadLakes(document_, shapes, result)) {
                           return;
                       }
                       JsonWriter json;
                       json.BeginObject().Key("file").Text(document_.GetLevel().land.water).Key("lakes").BeginArray();
                       float drawn = 0.0f;
                       for (size_t i = 0; i < shapes.size(); ++i) {
                           const WaterShape& shape = shapes[i];
                           const float area = GetWaterShapeArea(shape);
                           drawn += area;
                           json.BeginObject().Key("index").Integer(static_cast<long long>(i)).Key("points").Text(FormatPoints(shape.points));
                           json.Key("level").Text(shape.has_level ? FormatNumber(shape.level) : "");
                           json.Key("depth").Text(shape.has_depth ? FormatNumber(shape.depth) : "").Key("shore").Text(shape.has_shore ? FormatNumber(shape.shore) : "");
                           json.Key("bed").Text(GetWaterBedName(shape.bed)).Key("area").Number(static_cast<double>(area)).EndObject();
                           result.message += (i > 0 ? "\n" : "") + std::string("lake ") + std::to_string(i) + ": " + std::to_string(shape.points.size()) + " points, " +
                                             FormatNumber(area / 10000.0f) + " ha drawn, bed " + GetWaterBedName(shape.bed);
                       }
                       json.EndArray().Key("text").Text(document_.GetWaterText());
                       // The water there is: it fills ground lower than its level joined to it.
                       if (land_.GetLand() != nullptr) {
                           float water = 0.0f;
                           json.Key("water").BeginArray();
                           for (const Lake& one : land_.GetLand()->GetInfo().lakes) {
                               water += one.area;
                               json.BeginObject().Key("level").Number(static_cast<double>(one.level)).Key("area").Number(static_cast<double>(one.area));
                               json.Key("depth").Number(static_cast<double>(one.max_depth)).Key("x").Number(static_cast<double>(one.center.x));
                               json.Key("z").Number(static_cast<double>(one.center.y)).EndObject();
                           }
                           json.EndArray();
                           if (document_.GetLevel().land.water_mask.empty() && drawn > 0.0f && water > 2.0f * drawn) {
                               result.message += "\nthe water spread beyond the outlines: " + FormatNumber(water / 10000.0f) + " ha in place of " + FormatNumber(drawn / 10000.0f) +
                                                 " ha drawn (it fills the ground lower than its level joined to it)";
                           }
                       }
                       result.data = json.EndObject().GetText();
                   }});
    commands_.Add({"water.add_lake", "Add a lake", "A lake from its outline on the land (map meters, as land.stroke's points); built by land.build (a small land in a window by itself). "
                   "The level gets its file of lakes (LEVEL.water) if it has none.",
                   CommandKind::Change, {Argument("points", "text", "x and z in turn, at least three points", true), level, depth, shore, [&bed]() {
                                            CommandParameter natural = bed;
                                            natural.initial = "natural";
                                            return natural;
                                        }()},
                   "", [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       WaterShape shape;
                       shape.bed = WaterBed::Natural;
                       if (!ReadLakes(document_, shapes, result) || !ReadPoints(call.Get("points"), shape.points, result) || !SetLakeSettings(call, shape, result)) {
                           return;
                       }
                       if (GetWaterShapeArea(shape) <= 0.0f) {
                           result.Fail("the outline encloses nothing");
                           result.error.argument = "points";
                           return;
                       }
                       shapes.push_back(shape);
                       if (!StoreLakes(document_, shapes, result)) {
                           return;
                       }
                       land_.SetDrawingWater(false);
                       land_.SelectLake(static_cast<int>(shapes.size()) - 1);
                       result.message = "lake " + std::to_string(shapes.size() - 1) + ": " + std::to_string(shape.points.size()) + " points, " +
                                        FormatNumber(GetWaterShapeArea(shape) / 10000.0f) + " ha";
                       result.data = JsonWriter().BeginObject().Key("index").Integer(static_cast<long long>(shapes.size()) - 1).EndObject().GetText();
                   }});
    commands_.Add({"water.set_lake", "Lake's settings", "A lake's level, depth, shore and bed; an empty value gives it back to the land's (the level: from its shore).",
                   CommandKind::Change, {lake, level, depth, shore, bed}, "", [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       size_t index = 0;
                       if (!ReadLakes(document_, shapes, result) || !FindLake(call, shapes, index, result) || !SetLakeSettings(call, shapes[index], result)) {
                           return;
                       }
                       StoreLakes(document_, shapes, result);
                   }});
    commands_.Add({"water.set_points", "Lake's outline", "Puts another outline in place of a lake's.", CommandKind::Change,
                   {lake, Argument("points", "text", "x and z in turn, at least three points", true)}, "", [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       size_t index = 0;
                       if (!ReadLakes(document_, shapes, result) || !FindLake(call, shapes, index, result) || !ReadPoints(call.Get("points"), shapes[index].points, result)) {
                           return;
                       }
                       StoreLakes(document_, shapes, result);
                   }});
    commands_.Add({"water.move_point", "Move a point", "Moves one point of a lake's outline.", CommandKind::Change,
                   {lake, Argument("point", "integer", "its number, from 0", true), Argument("x", "number", "map meters", true), Argument("z", "number", "map meters", true)}, "",
                   [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       size_t index = 0;
                       size_t point = 0;
                       if (!ReadLakes(document_, shapes, result) || !FindLake(call, shapes, index, result) || !FindPoint(call, "point", shapes[index], point, result)) {
                           return;
                       }
                       shapes[index].points[point] = glm::vec2(static_cast<float>(call.GetNumber("x")), static_cast<float>(call.GetNumber("z")));
                       StoreLakes(document_, shapes, result);
                   }});
    commands_.Add({"water.insert_point", "Add a point", "Adds a point to a lake's outline after another.", CommandKind::Change,
                   {lake, Argument("after", "integer", "the point it comes after", true), Argument("x", "number", "map meters", true), Argument("z", "number", "map meters", true)}, "",
                   [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       size_t index = 0;
                       size_t after = 0;
                       if (!ReadLakes(document_, shapes, result) || !FindLake(call, shapes, index, result) || !FindPoint(call, "after", shapes[index], after, result)) {
                           return;
                       }
                       std::vector<glm::vec2>& points = shapes[index].points;
                       points.insert(points.begin() + static_cast<std::ptrdiff_t>(after) + 1, glm::vec2(static_cast<float>(call.GetNumber("x")), static_cast<float>(call.GetNumber("z"))));
                       StoreLakes(document_, shapes, result);
                   }});
    commands_.Add({"water.remove_point", "Remove a point", "Takes one point away from a lake's outline (three stay at least).", CommandKind::Change,
                   {lake, Argument("point", "integer", "its number, from 0", true)}, "", [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       size_t index = 0;
                       size_t point = 0;
                       if (!ReadLakes(document_, shapes, result) || !FindLake(call, shapes, index, result) || !FindPoint(call, "point", shapes[index], point, result)) {
                           return;
                       }
                       if (shapes[index].points.size() <= 3) {
                           result.Fail("a lake keeps at least three points", {"water.remove_lake"});
                           return;
                       }
                       shapes[index].points.erase(shapes[index].points.begin() + static_cast<std::ptrdiff_t>(point));
                       StoreLakes(document_, shapes, result);
                   }});
    commands_.Add({"water.remove_lake", "Remove a lake", "Takes a lake away; the ground it was dug into comes back with the next build.", CommandKind::Change, {lake}, "",
                   [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       size_t index = 0;
                       if (!ReadLakes(document_, shapes, result) || !FindLake(call, shapes, index, result)) {
                           return;
                       }
                       shapes.erase(shapes.begin() + static_cast<std::ptrdiff_t>(index));
                       if (StoreLakes(document_, shapes, result)) {
                           land_.SelectLake(-1);
                       }
                   }});
    commands_.Add({"water.draw", "Draw a lake", "In the scene, clicks on the land put the points of a new lake's outline; a click on the first point, or Enter, closes it "
                   "(water.add_lake), Backspace takes the last point back, Escape stops.",
                   CommandKind::View, {Argument("on", "bool", "1: draw", false, "1")}, "", [this](CommandCall& call, R& result) {
                       const bool on = call.GetBool("on", true);
                       if (on && (document_.GetLevel().world.empty() || document_.GetLevel().land_source != LevelLandSource::Heights)) {
                           result.Fail("lakes are drawn on land from heights (land.add, or land.source kind=heights)");
                           return;
                       }
                       land_.SetBrush(land_.GetBrush(), false);
                       land_.SetDrawingWater(on);
                   }});
    commands_.Add({"water.select", "Select a lake", "Shows a lake's points in the scene: dragged they move, a click on its line adds one, Ctrl and a click takes one away.",
                   CommandKind::View, {Argument("lake", "integer", "its number; -1: none", true)}, "", [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       const int number = static_cast<int>(call.GetNumber("lake", -1.0));
                       if (number >= 0) {
                           size_t index = 0;
                           if (!ReadLakes(document_, shapes, result) || !FindLake(call, shapes, index, result)) {
                               return;
                           }
                       }
                       land_.SetDrawingWater(false);
                       land_.SelectLake(number);
                   }});
}

bool EditorApp::WaterInScene(const Camera& camera, const ImVec2& corner, const ImVec2& size, const EditorRay& ray) {
    LevelLand* land = land_.GetLand();
    const bool drawing = land_.IsDrawingWater();
    const int selected = land_.GetSelectedLake();
    if (land == nullptr || (!drawing && selected < 0)) {
        water_drag_point_ = -1;
        land_.SetHeld(false);
        return false;
    }
    std::vector<WaterShape> shapes;
    std::string error;
    if (!document_.GetWaterText().empty()) {
        ParseWaterShapes(document_.GetWaterText(), shapes, error);
    }
    const glm::dvec3 origin = document_.GetLevel().world_origin;
    const glm::mat4 view = glm::lookAt(glm::vec3(0.0f), glm::vec3(glm::normalize(camera.target - camera.position)), camera.up);
    const glm::mat4 projection = glm::perspective(glm::radians(camera.vertical_fov_degrees), size.x / size.y, 0.1f, 20000.0f);
    // A place of the map on the screen, on the ground.
    const auto to_screen = [&](glm::vec2 place, ImVec2& out) {
        glm::dvec3 at = origin + glm::dvec3(static_cast<double>(place.x), 0.0, static_cast<double>(place.y));
        at.y = land->GetHeight(at.x, at.z) + 0.15;
        const glm::vec4 clip = projection * view * glm::vec4(glm::vec3(at - camera.position), 1.0f);
        if (clip.w <= 0.1f) {
            return false;
        }
        out = ImVec2(corner.x + (clip.x / clip.w * 0.5f + 0.5f) * size.x, corner.y + (0.5f - clip.y / clip.w * 0.5f) * size.y);
        return true;
    };
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(corner, ImVec2(corner.x + size.x, corner.y + size.y), true);
    // A line along the ground, in steps that follow it.
    const auto line = [&](glm::vec2 from, glm::vec2 to, ImU32 color, float thickness) {
        const int steps = std::clamp(static_cast<int>(glm::length(to - from) / 2.0f), 1, 64);
        ImVec2 before;
        bool has_before = false;
        for (int i = 0; i <= steps; ++i) {
            ImVec2 now;
            if (!to_screen(glm::mix(from, to, static_cast<float>(i) / static_cast<float>(steps)), now)) {
                has_before = false;
                continue;
            }
            if (has_before) {
                draw->AddLine(before, now, color, thickness);
            }
            before = now;
            has_before = true;
        }
    };
    const ImU32 outline = IM_COL32(80, 170, 255, 220);
    const ImU32 chosen = IM_COL32(255, 220, 80, 255);
    for (size_t i = 0; i < shapes.size(); ++i) {
        std::vector<glm::vec2> points = shapes[i].points;
        if (static_cast<int>(i) == selected && water_drag_point_ >= 0 && static_cast<size_t>(water_drag_point_) < points.size()) {
            points[static_cast<size_t>(water_drag_point_)] = water_drag_place_;
        }
        for (size_t a = 0; a < points.size(); ++a) {
            line(points[a], points[(a + 1) % points.size()], static_cast<int>(i) == selected ? chosen : outline, static_cast<int>(i) == selected ? 2.5f : 1.5f);
        }
    }
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const auto close_to = [&mouse](const ImVec2& at, float pixels) { return (at.x - mouse.x) * (at.x - mouse.x) + (at.y - mouse.y) * (at.y - mouse.y) <= pixels * pixels; };
    glm::dvec3 place(0.0);
    const bool over = (scene_hovered_ || water_drag_point_ >= 0) && land->FindGround(ray.origin, ray.direction, 5000.0, place);
    const glm::vec2 at(static_cast<float>(place.x - origin.x), static_cast<float>(place.z - origin.z));
    const bool clicked = scene_hovered_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    const bool typing = ImGui::GetIO().WantTextInput;
    bool took = false;
    if (drawing) {
        std::vector<glm::vec2>& points = land_.GetDrawnPoints();
        for (size_t a = 0; a + 1 < points.size(); ++a) {
            line(points[a], points[a + 1], chosen, 2.5f);
        }
        if (!points.empty() && over) {
            line(points.back(), at, chosen, 1.5f);
            if (points.size() >= 2) {
                line(at, points.front(), IM_COL32(255, 220, 80, 110), 1.0f);
            }
        }
        ImVec2 first;
        const bool closes = points.size() >= 3 && to_screen(points.front(), first) && close_to(first, 10.0f);
        for (size_t a = 0; a < points.size(); ++a) {
            ImVec2 dot;
            if (to_screen(points[a], dot)) {
                draw->AddCircleFilled(dot, a == 0 ? (closes ? 8.0f : 6.0f) : 4.0f, chosen);
            }
        }
        if (clicked && closes) {
            ui_.Run("water.add_lake", {{"points", FormatPoints(points)}});
        } else if (clicked && over) {
            points.push_back(at);  // a point of the outline being drawn: the lake is made when it is closed
        }
        if (!typing && ImGui::IsKeyPressed(ImGuiKey_Enter, false) && points.size() >= 3) {  // command: water.add_lake
            ui_.Run("water.add_lake", {{"points", FormatPoints(points)}});
        } else if (!typing && ImGui::IsKeyPressed(ImGuiKey_Backspace, false) && !points.empty()) {  // view: the outline being drawn loses its last point
            points.pop_back();
        } else if (!typing && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {  // command: water.draw
            ui_.Run("water.draw", {{"on", "0"}});
        }
        took = true;
    } else if (static_cast<size_t>(selected) < shapes.size()) {
        const std::vector<glm::vec2>& points = shapes[static_cast<size_t>(selected)].points;
        int hovered_point = -1;
        int hovered_line = -1;
        ImVec2 hovered_at;
        for (size_t a = 0; a < points.size(); ++a) {
            ImVec2 dot;
            if (to_screen(water_drag_point_ == static_cast<int>(a) ? water_drag_place_ : points[a], dot)) {
                const bool here = water_drag_point_ < 0 && hovered_point < 0 && close_to(dot, 8.0f);
                hovered_point = here ? static_cast<int>(a) : hovered_point;
                draw->AddCircleFilled(dot, here || water_drag_point_ == static_cast<int>(a) ? 7.0f : 5.0f, chosen);
            }
        }
        if (hovered_point < 0 && over) {
            // The nearest line within a few pixels: a click adds a point there.
            for (size_t a = 0; a < points.size() && hovered_line < 0; ++a) {
                ImVec2 p;
                ImVec2 q;
                if (!to_screen(points[a], p) || !to_screen(points[(a + 1) % points.size()], q)) {
                    continue;
                }
                const glm::vec2 d(q.x - p.x, q.y - p.y);
                const float t = std::clamp(glm::dot(glm::vec2(mouse.x - p.x, mouse.y - p.y), d) / std::max(glm::dot(d, d), 1e-6f), 0.0f, 1.0f);
                const ImVec2 closest(p.x + d.x * t, p.y + d.y * t);
                if (t > 0.0f && t < 1.0f && close_to(closest, 6.0f)) {
                    hovered_line = static_cast<int>(a);
                    hovered_at = closest;
                }
            }
            if (hovered_line >= 0) {
                draw->AddCircle(hovered_at, 6.0f, chosen, 0, 2.0f);
            }
        }
        if (water_drag_point_ >= 0) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                water_drag_place_ = over ? at : water_drag_place_;
            } else {
                ui_.Run("water.move_point", {{"lake", std::to_string(selected)}, {"point", std::to_string(water_drag_point_)}, {"x", FormatNumber(water_drag_place_.x)},
                                             {"z", FormatNumber(water_drag_place_.y)}});
                water_drag_point_ = -1;
            }
            took = true;
        } else if (clicked && hovered_point >= 0 && ImGui::GetIO().KeyCtrl) {
            ui_.Run("water.remove_point", {{"lake", std::to_string(selected)}, {"point", std::to_string(hovered_point)}});
            took = true;
        } else if (clicked && hovered_point >= 0) {
            water_drag_point_ = hovered_point;
            water_drag_place_ = points[static_cast<size_t>(hovered_point)];
            took = true;
        } else if (clicked && hovered_line >= 0) {
            ui_.Run("water.insert_point", {{"lake", std::to_string(selected)}, {"after", std::to_string(hovered_line)}, {"x", FormatNumber(at.x)}, {"z", FormatNumber(at.y)}});
            took = true;
        }
        if (!typing && water_drag_point_ < 0 && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {  // command: water.select
            ui_.Run("water.select", {{"lake", "-1"}});
        }
    }
    land_.SetHeld(water_drag_point_ >= 0);
    draw->PopClipRect();
    return took;
}

} // namespace poligon

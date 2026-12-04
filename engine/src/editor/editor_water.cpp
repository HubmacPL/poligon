// Lakes and rivers drawn on the level's land: the commands, and drawing and correcting their outlines and axes in the scene.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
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

// Where the lakes (or the rivers) are among the shapes: lake N is the Nth "water" block of the file, river N the Nth
// "river" block.
std::vector<size_t> IndicesOf(const std::vector<WaterShape>& shapes, WaterKind kind) {
    std::vector<size_t> found;
    for (size_t i = 0; i < shapes.size(); ++i) {
        if (shapes[i].kind == kind) {
            found.push_back(i);
        }
    }
    return found;
}

// The shape a lake's or a river's number names (argument "lake" or "river").
bool FindWater(const CommandCall& call, WaterKind kind, const std::vector<WaterShape>& shapes, size_t& index, R& result) {
    const char* argument = kind == WaterKind::Lake ? "lake" : "river";
    const std::vector<size_t> all = IndicesOf(shapes, kind);
    const double number = call.GetNumber(argument, -1.0);
    if (number < 0.0 || number != std::floor(number) || number >= static_cast<double>(all.size())) {
        result.Fail("there is no " + std::string(argument) + " " + call.Get(argument) + " (water." + argument + "s: " + std::to_string(all.size()) + ")");
        result.error.argument = argument;
        return false;
    }
    index = all[static_cast<size_t>(number)];
    return true;
}

bool FindLake(const CommandCall& call, const std::vector<WaterShape>& shapes, size_t& lake, R& result) {
    return FindWater(call, WaterKind::Lake, shapes, lake, result);
}

// A river's points as text: x, z and width of each.
std::string FormatAxis(const WaterShape& river) {
    std::string text;
    for (size_t i = 0; i < river.points.size(); ++i) {
        text += (text.empty() ? "" : " ") + FormatNumber(river.points[i].x) + " " + FormatNumber(river.points[i].y) + " " + FormatNumber(river.widths[i]);
    }
    return text;
}

bool ReadAxis(const std::string& text, WaterShape& river, R& result) {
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
    if (values.size() % 3 != 0 || values.size() < 6) {
        result.Fail("points are x, z and the width of the water there in turn, at least two of them, the source first");
        result.error.argument = "points";
        return false;
    }
    river.points.clear();
    river.widths.clear();
    river.levels.clear();
    for (size_t i = 0; i < values.size(); i += 3) {
        if (!(values[i + 2] > 0.0f)) {
            result.Fail("a width is meters above zero");
            result.error.argument = "points";
            return false;
        }
        river.points.emplace_back(values[i], values[i + 1]);
        river.widths.push_back(values[i + 2]);
        river.levels.push_back(std::numeric_limits<float>::quiet_NaN());
    }
    return true;
}

// The steepest fall of a river over at least 20 m of its axis (or its whole length), a share.
float GetSteepestFall(const River& river) {
    float steepest = 0.0f;
    float along_i = 0.0f;
    for (size_t i = 0; i < river.stations.size(); ++i) {
        float along_j = along_i;
        for (size_t j = i + 1; j < river.stations.size(); ++j) {
            along_j += glm::length(river.stations[j].position - river.stations[j - 1].position);
            if (along_j - along_i >= 20.0f || j + 1 == river.stations.size()) {
                steepest = std::max(steepest, (river.stations[i].level - river.stations[j].level) / std::max(along_j - along_i, 1e-3f));
                break;
            }
        }
        if (i + 1 < river.stations.size()) {
            along_i += glm::length(river.stations[i + 1].position - river.stations[i].position);
        }
    }
    return steepest;
}

// A point of a lake an argument names.
bool FindPoint(const CommandCall& call, const char* argument, const WaterShape& shape, size_t& point, R& result) {
    const double number = call.GetNumber(argument, -1.0);
    if (number < 0.0 || number != std::floor(number) || number >= static_cast<double>(shape.points.size())) {
        result.Fail("it has no point " + call.Get(argument) + " (it has " + std::to_string(shape.points.size()) + ")");
        result.error.argument = argument;
        return false;
    }
    point = static_cast<size_t>(number);
    return true;
}

// level, depth, shore, bank, bank_slope, bed and outline of a call; an empty value takes one away (the land's, or the
// level from the shore).
bool SetLakeSettings(const CommandCall& call, WaterShape& shape, R& result) {
    for (const char* name : {"bank", "bank_slope"}) {
        if (!call.Has(name)) {
            continue;
        }
        const bool slope = std::string(name) == "bank_slope";
        bool& has = slope ? shape.has_bank_slope : shape.has_bank;
        float& value = slope ? shape.bank_slope : shape.bank;
        if (call.Get(name).empty()) {
            has = false;
            continue;
        }
        char* end = nullptr;
        const float number = std::strtof(call.Get(name).c_str(), &end);
        if (*end != '\0' || !std::isfinite(number) || number < 0.0f || (slope && !(number > 0.0f))) {
            result.Fail(slope ? "bank_slope is meters across per meter down, above zero" : "bank is meters, 0 or more");
            result.error.argument = name;
            return false;
        }
        has = true;
        value = number;
    }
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
        result.Fail("a bed is default (the land's), dish, natural or channel", {"default", "dish", "natural", "channel"});
        result.error.argument = "bed";
        return false;
    }
    if (call.Has("outline") && !FindWaterOutline(call.Get("outline"), shape.outline)) {
        result.Fail("an outline is straight or curved", {"straight", "curved"});
        result.error.argument = "outline";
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
    CommandParameter bed = Argument("bed", "text", "dish, natural, channel, or default (the land's, land.water_bed)", false, "as it is");
    bed.choices = {"default", "dish", "natural", "channel"};
    const CommandParameter bank = Argument("bank", "number", "meters its banks stand above its water; empty: the land's (land.water_bank)", false, "as it is");
    const CommandParameter bank_slope = Argument("bank_slope", "number", "meters across per meter down from its banks to the water; empty: the land's", false, "as it is");
    CommandParameter outline = Argument("outline", "text", "straight (from point to point) or curved (a smooth curve through its points)", false, "as it is");
    outline.choices = {"straight", "curved"};
    commands_.Add({"water.lakes", "Lakes", "The lakes drawn on the land, as their file's text, and the water the land has now (after land.build).", CommandKind::Query, {}, "",
                   [this](CommandCall&, R& result) {
                       std::vector<WaterShape> shapes;
                       if (!ReadLakes(document_, shapes, result)) {
                           return;
                       }
                       JsonWriter json;
                       json.BeginObject().Key("file").Text(document_.GetLevel().land.water).Key("lakes").BeginArray();
                       float drawn = 0.0f;
                       const std::vector<size_t> lakes = IndicesOf(shapes, WaterKind::Lake);
                       for (size_t i = 0; i < lakes.size(); ++i) {
                           const WaterShape& shape = shapes[lakes[i]];
                           const float area = GetWaterShapeArea(shape);
                           drawn += area;
                           json.BeginObject().Key("index").Integer(static_cast<long long>(i)).Key("points").Text(FormatPoints(shape.points));
                           json.Key("level").Text(shape.has_level ? FormatNumber(shape.level) : "");
                           json.Key("depth").Text(shape.has_depth ? FormatNumber(shape.depth) : "").Key("shore").Text(shape.has_shore ? FormatNumber(shape.shore) : "");
                           json.Key("bank").Text(shape.has_bank ? FormatNumber(shape.bank) : "").Key("bank_slope").Text(shape.has_bank_slope ? FormatNumber(shape.bank_slope) : "");
                           json.Key("bed").Text(GetWaterBedName(shape.bed)).Key("outline").Text(GetWaterOutlineName(shape.outline));
                           json.Key("area").Number(static_cast<double>(area)).EndObject();
                           result.message += (i > 0 ? "\n" : "") + std::string("lake ") + std::to_string(i) + ": " + std::to_string(shape.points.size()) + " points, " +
                                             FormatNumber(area / 10000.0f) + " ha drawn, bed " + GetWaterBedName(shape.bed) + ", " + GetWaterOutlineName(shape.outline);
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
                   CommandKind::Change,
                   {Argument("points", "text", "x and z in turn, at least three points", true), level, depth, shore, [&bed]() {
                        CommandParameter natural = bed;
                        natural.initial = "natural";
                        return natural;
                    }(),
                    Argument("bank", "number", "meters its banks stand above its water", false, "0.3"), Argument("bank_slope", "number", "meters across per meter down", false, "8"),
                    [&outline]() {
                        CommandParameter curved = outline;
                        curved.initial = "curved";
                        return curved;
                    }()},
                   "", [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       WaterShape shape;
                       shape.bed = WaterBed::Natural;
                       shape.outline = WaterOutline::Curved;  // a natural shore from the points clicked
                       // A gentle way down to a lake drawn here, its water a little under the land.
                       shape.has_bank = shape.has_bank_slope = true;
                       shape.bank = 0.3f;
                       shape.bank_slope = 8.0f;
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
                       const int index = static_cast<int>(IndicesOf(shapes, WaterKind::Lake).size()) - 1;
                       land_.SetDrawingWater(false);
                       land_.SelectLake(index);
                       result.message = "lake " + std::to_string(index) + ": " + std::to_string(shape.points.size()) + " points, " +
                                        FormatNumber(GetWaterShapeArea(shape) / 10000.0f) + " ha";
                       result.data = JsonWriter().BeginObject().Key("index").Integer(index).EndObject().GetText();
                   }});
    commands_.Add({"water.set_lake", "Lake's settings", "A lake's level, depth, shore, bed, banks and outline; an empty value gives it back to the land's (the level: from its shore).",
                   CommandKind::Change, {lake, level, depth, shore, bed, bank, bank_slope, outline}, "", [this](CommandCall& call, R& result) {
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
    CommandParameter kind = Argument("kind", "text", "lake or river", false, "lake");
    kind.choices = {"lake", "river"};
    commands_.Add({"water.draw", "Draw a lake or a river", "In the scene, clicks on the land put the points of a new lake's outline (a click on the first point, or "
                   "Enter, closes it: water.add_lake) or of a river's axis from its source (Enter ends it: water.add_river); Backspace takes the last point back, "
                   "Escape stops.",
                   CommandKind::View, {Argument("on", "bool", "1: draw", false, "1"), kind, Argument("width", "number", "a new river's width, meters", false, "8")}, "",
                   [this](CommandCall& call, R& result) {
                       const bool on = call.GetBool("on", true);
                       if (on && (document_.GetLevel().world.empty() || document_.GetLevel().land_source != LevelLandSource::Heights)) {
                           result.Fail("water is drawn on land from heights (land.add, or land.source kind=heights)");
                           return;
                       }
                       if (call.Has("kind") && call.Get("kind") != "lake" && call.Get("kind") != "river") {
                           result.Fail("water is a lake or a river", {"lake", "river"});
                           result.error.argument = "kind";
                           return;
                       }
                       const double width = call.GetNumber("width", static_cast<double>(land_.GetRiverWidth()));
                       if (!(width > 0.0) || width > 2000.0) {
                           result.Fail("a river's width is meters above zero");
                           result.error.argument = "width";
                           return;
                       }
                       land_.SetBrush(land_.GetBrush(), false);
                       land_.SetRiverWidth(static_cast<float>(width));
                       land_.SetDrawingWater(on, call.Get("kind", "lake") == "river");
                   }});
    commands_.Add({"water.select", "Select a lake or a river", "Shows a lake's points, or a river's axis, in the scene: dragged they move, a click on its line adds one, "
                   "Ctrl and a click takes one away; a river's square handles set its width.",
                   CommandKind::View, {Argument("lake", "integer", "its number; -1: none"), Argument("river", "integer", "its number; -1: none")}, "", [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       size_t index = 0;
                       const int lake = static_cast<int>(call.GetNumber("lake", -1.0));
                       const int river = static_cast<int>(call.GetNumber("river", -1.0));
                       if ((lake >= 0 && (!ReadLakes(document_, shapes, result) || !FindWater(call, WaterKind::Lake, shapes, index, result))) ||
                           (river >= 0 && (!ReadLakes(document_, shapes, result) || !FindWater(call, WaterKind::River, shapes, index, result)))) {
                           return;
                       }
                       land_.SetDrawingWater(false);
                       land_.SelectLake(lake);
                       land_.SelectRiver(lake >= 0 ? -1 : river);
                   }});
    AddRiverCommands();
}

void EditorApp::AddRiverCommands() {
    const CommandParameter river = Argument("river", "integer", "its number from water.rivers", true);
    const CommandParameter depth = Argument("depth", "number", "meters in the middle; empty: the land's (land.water_depth)", false, "as it is");
    const CommandParameter shore = Argument("shore", "number", "meters: a dish deepens over them, a natural bed's shallow shelf; empty: the land's", false, "as it is");
    CommandParameter bed = Argument("bed", "text", "dish, natural, channel, or default (the land's, land.water_bed)", false, "as it is");
    bed.choices = {"default", "dish", "natural", "channel"};
    const CommandParameter point = Argument("point", "integer", "its number from the source, from 0", true);
    const CommandParameter bank = Argument("bank", "number", "meters its banks stand above its water; empty: the land's (land.water_bank)", false, "as it is");
    const CommandParameter bank_slope = Argument("bank_slope", "number", "meters across per meter down from its banks to the water; empty: the land's", false, "as it is");
    commands_.Add({"water.rivers", "Rivers", "The rivers drawn on the land, and what the land made of them (after land.build): the level from the source to the mouth, "
                   "its profile with the ground under its axis, its steepest fall, its water; warnings for a fall over 5% and water spread past twice its width.",
                   CommandKind::Query, {}, "", [this](CommandCall&, R& result) {
                       std::vector<WaterShape> shapes;
                       if (!ReadLakes(document_, shapes, result)) {
                           return;
                       }
                       const std::vector<size_t> rivers = IndicesOf(shapes, WaterKind::River);
                       const LevelLand* land = land_.GetLand();
                       const std::vector<River>* laid = land != nullptr ? &land->GetInfo().rivers : nullptr;
                       JsonWriter json;
                       json.BeginObject().Key("rivers").BeginArray();
                       for (size_t i = 0; i < rivers.size(); ++i) {
                           const WaterShape& shape = shapes[rivers[i]];
                           std::string levels;
                           for (const float level : shape.levels) {
                               levels += (levels.empty() ? "" : " ") + (std::isnan(level) ? std::string("-") : FormatNumber(level));
                           }
                           const float drawn = GetWaterShapeArea(shape);
                           json.BeginObject().Key("index").Integer(static_cast<long long>(i)).Key("points").Text(FormatAxis(shape)).Key("levels").Text(levels);
                           json.Key("depth").Text(shape.has_depth ? FormatNumber(shape.depth) : "").Key("shore").Text(shape.has_shore ? FormatNumber(shape.shore) : "");
                           json.Key("bank").Text(shape.has_bank ? FormatNumber(shape.bank) : "").Key("bank_slope").Text(shape.has_bank_slope ? FormatNumber(shape.bank_slope) : "");
                           json.Key("bed").Text(GetWaterBedName(shape.bed)).Key("area").Number(static_cast<double>(drawn));
                           result.message += (i > 0 ? "\n" : "") + std::string("river ") + std::to_string(i) + ": " + std::to_string(shape.points.size()) + " points";
                           if (laid != nullptr && i < laid->size() && !(*laid)[i].stations.empty()) {
                               const River& made = (*laid)[i];
                               const float fall = GetSteepestFall(made);
                               const float length = GetRiverLength(made);
                               json.Key("source_level").Number(static_cast<double>(made.stations.front().level)).Key("mouth_level").Number(static_cast<double>(made.stations.back().level));
                               json.Key("length").Number(static_cast<double>(length)).Key("steepest_fall").Number(static_cast<double>(fall)).Key("water").Number(static_cast<double>(made.area));
                               json.Key("raised").Number(static_cast<double>(made.raised));
                               json.Key("profile").BeginArray();
                               float along = 0.0f;
                               const size_t step = std::max<size_t>(1, made.stations.size() / 64);
                               for (size_t k = 0; k < made.stations.size(); ++k) {
                                   if (k > 0) {
                                       along += glm::length(made.stations[k].position - made.stations[k - 1].position);
                                   }
                                   if (k % step == 0 || k + 1 == made.stations.size()) {
                                       const glm::dvec3 origin = land->GetInfo().world_origin;
                                       const double ground = land->GetHeight(origin.x + static_cast<double>(made.stations[k].position.x),
                                                                             origin.z + static_cast<double>(made.stations[k].position.y)) - origin.y;
                                       json.BeginArray().Number(static_cast<double>(along)).Number(static_cast<double>(made.stations[k].level)).Number(ground).EndArray();
                                   }
                               }
                               json.EndArray();
                               char text[160];
                               std::snprintf(text, sizeof(text), ", %.0f m, level %.2f to %.2f, steepest fall %.1f%%", static_cast<double>(length),
                                             static_cast<double>(made.stations.front().level), static_cast<double>(made.stations.back().level), static_cast<double>(fall * 100.0f));
                               result.message += text;
                               if (fall > 0.05f) {
                                   result.message += "\n  falls more than 5% (rapids and falls are not made: give it levels, or more points)";
                               }
                               if (made.raised > 0.05f) {
                                   result.message += "\n  the water it ends in stands higher than its banks would have it: lifted up to " + FormatNumber(made.raised) +
                                                     " m (it would flow uphill; give it levels, or lower that water)";
                               }
                               if (GetTightestBend(made) < 1.0f) {
                                   result.message += "\n  a bend tighter than half its width (its inner bank is pinched there): more points, or a wider curve";
                               }
                               if (drawn > 0.0f && made.area > 2.0f * drawn) {
                                   result.message += "\n  its water spread past its banks: " + FormatNumber(made.area / 10000.0f) + " ha in place of " + FormatNumber(drawn / 10000.0f) +
                                                     " ha (a level above its banks fills the ground lower than it, joined to it)";
                               }
                           }
                           json.EndObject();
                       }
                       result.data = json.EndArray().Key("text").Text(document_.GetWaterText()).EndObject().GetText();
                   }});
    commands_.Add({"water.add_river", "Add a river", "A river from its axis on the land, its source first (map meters, as land.stroke's points), with the width of its water at each "
                   "point; its level comes from its banks until levels are given (water.set_river_point). Built by land.build (a small land in a window by itself).",
                   CommandKind::Change,
                   {Argument("points", "text", "x, z and width in turn, at least two points, the source first", true), depth, shore, [&bed]() {
                        CommandParameter channel = bed;
                        channel.initial = "channel";
                        return channel;
                    }(),
                    Argument("bank", "number", "meters its banks stand above its water", false, "0.5"), Argument("bank_slope", "number", "meters across per meter down", false, "2")},
                   "", [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       WaterShape shape;
                       shape.kind = WaterKind::River;
                       // A channel 1.5 m deep: its banks go on under the water, so its edge is clear.
                       shape.bed = WaterBed::Channel;
                       shape.has_depth = true;
                       shape.depth = 1.5f;
                       // Its water a little under the land, its banks 1 in 2.
                       shape.has_bank = shape.has_bank_slope = true;
                       shape.bank = 0.5f;
                       shape.bank_slope = 2.0f;
                       if (!ReadLakes(document_, shapes, result) || !ReadAxis(call.Get("points"), shape, result) || !SetLakeSettings(call, shape, result)) {
                           return;
                       }
                       shapes.push_back(shape);
                       if (!StoreLakes(document_, shapes, result)) {
                           return;
                       }
                       const int index = static_cast<int>(IndicesOf(shapes, WaterKind::River).size()) - 1;
                       land_.SetDrawingWater(false);
                       land_.SelectRiver(index);
                       result.message = "river " + std::to_string(index) + ": " + std::to_string(shape.points.size()) + " points";
                       result.data = JsonWriter().BeginObject().Key("index").Integer(index).EndObject().GetText();
                   }});
    commands_.Add({"water.set_river", "River's settings", "A river's depth, shore and bed; an empty value gives it back to the land's.", CommandKind::Change,
                   {river, depth, shore, bed, bank, bank_slope}, "", [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       size_t index = 0;
                       if (call.Has("level")) {
                           result.Fail("a river's level is given at its points (water.set_river_point)");
                           result.error.argument = "level";
                           return;
                       }
                       if (!ReadLakes(document_, shapes, result) || !FindWater(call, WaterKind::River, shapes, index, result) || !SetLakeSettings(call, shapes[index], result)) {
                           return;
                       }
                       StoreLakes(document_, shapes, result);
                   }});
    commands_.Add({"water.set_river_point", "River's point", "Moves a point of a river's axis, sets the width of its water there, or its level (empty: from its banks); "
                   "what is left out stays.",
                   CommandKind::Change,
                   {river, point, Argument("x", "number", "map meters"), Argument("z", "number", "map meters"), Argument("width", "number", "meters"),
                    Argument("level", "number", "meters; empty: from its banks")},
                   "", [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       size_t index = 0;
                       size_t at = 0;
                       if (!ReadLakes(document_, shapes, result) || !FindWater(call, WaterKind::River, shapes, index, result) || !FindPoint(call, "point", shapes[index], at, result)) {
                           return;
                       }
                       WaterShape& shape = shapes[index];
                       shape.points[at] = glm::vec2(static_cast<float>(call.GetNumber("x", static_cast<double>(shape.points[at].x))),
                                                    static_cast<float>(call.GetNumber("z", static_cast<double>(shape.points[at].y))));
                       if (call.Has("width")) {
                           const double width = call.GetNumber("width", -1.0);
                           if (!(width > 0.0)) {
                               result.Fail("a width is meters above zero");
                               result.error.argument = "width";
                               return;
                           }
                           shape.widths[at] = static_cast<float>(width);
                       }
                       if (call.Has("level")) {
                           shape.levels[at] = call.Get("level").empty() ? std::numeric_limits<float>::quiet_NaN() : static_cast<float>(call.GetNumber("level"));
                       }
                       StoreLakes(document_, shapes, result);
                   }});
    commands_.Add({"water.insert_river_point", "Add a river's point", "Adds a point to a river's axis after another; its width between theirs unless given.",
                   CommandKind::Change,
                   {river, Argument("after", "integer", "the point it comes after", true), Argument("x", "number", "map meters", true), Argument("z", "number", "map meters", true),
                    Argument("width", "number", "meters", false, "between its neighbors'")},
                   "", [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       size_t index = 0;
                       size_t after = 0;
                       if (!ReadLakes(document_, shapes, result) || !FindWater(call, WaterKind::River, shapes, index, result) || !FindPoint(call, "after", shapes[index], after, result)) {
                           return;
                       }
                       WaterShape& shape = shapes[index];
                       const float width = after + 1 < shape.widths.size() ? 0.5f * (shape.widths[after] + shape.widths[after + 1]) : shape.widths[after];
                       const std::ptrdiff_t place = static_cast<std::ptrdiff_t>(after) + 1;
                       shape.points.insert(shape.points.begin() + place, glm::vec2(static_cast<float>(call.GetNumber("x")), static_cast<float>(call.GetNumber("z"))));
                       shape.widths.insert(shape.widths.begin() + place, static_cast<float>(call.GetNumber("width", static_cast<double>(width))));
                       shape.levels.insert(shape.levels.begin() + place, std::numeric_limits<float>::quiet_NaN());
                       StoreLakes(document_, shapes, result);
                   }});
    commands_.Add({"water.remove_river_point", "Remove a river's point", "Takes one point away from a river's axis (two stay at least).", CommandKind::Change, {river, point}, "",
                   [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       size_t index = 0;
                       size_t at = 0;
                       if (!ReadLakes(document_, shapes, result) || !FindWater(call, WaterKind::River, shapes, index, result) || !FindPoint(call, "point", shapes[index], at, result)) {
                           return;
                       }
                       WaterShape& shape = shapes[index];
                       if (shape.points.size() <= 2) {
                           result.Fail("a river keeps at least two points", {"water.remove_river"});
                           return;
                       }
                       const std::ptrdiff_t place = static_cast<std::ptrdiff_t>(at);
                       shape.points.erase(shape.points.begin() + place);
                       shape.widths.erase(shape.widths.begin() + place);
                       shape.levels.erase(shape.levels.begin() + place);
                       StoreLakes(document_, shapes, result);
                   }});
    commands_.Add({"water.remove_river", "Remove a river", "Takes a river away; the ground it was dug into comes back with the next build.", CommandKind::Change, {river}, "",
                   [this](CommandCall& call, R& result) {
                       std::vector<WaterShape> shapes;
                       size_t index = 0;
                       if (!ReadLakes(document_, shapes, result) || !FindWater(call, WaterKind::River, shapes, index, result)) {
                           return;
                       }
                       shapes.erase(shapes.begin() + static_cast<std::ptrdiff_t>(index));
                       if (StoreLakes(document_, shapes, result)) {
                           land_.SelectRiver(-1);
                       }
                   }});
}

bool EditorApp::WaterInScene(const Camera& camera, const ImVec2& corner, const ImVec2& size, const EditorRay& ray) {
    LevelLand* land = land_.GetLand();
    const bool drawing = land_.IsDrawingWater();
    const bool drawing_river = drawing && land_.IsDrawingRiver();
    const int selected_lake = land_.GetSelectedLake();
    const int selected_river = land_.GetSelectedRiver();
    if (land == nullptr || (!drawing && selected_lake < 0 && selected_river < 0)) {
        water_drag_point_ = -1;
        water_drag_width_ = false;
        land_.SetHeld(false);
        return false;
    }
    std::vector<WaterShape> shapes;
    std::string error;
    if (!document_.GetWaterText().empty()) {
        ParseWaterShapes(document_.GetWaterText(), shapes, error);
    }
    const std::vector<size_t> lakes = IndicesOf(shapes, WaterKind::Lake);
    const std::vector<size_t> rivers = IndicesOf(shapes, WaterKind::River);
    const int selected_shape = selected_lake >= 0 && static_cast<size_t>(selected_lake) < lakes.size()      ? static_cast<int>(lakes[static_cast<size_t>(selected_lake)])
                               : selected_river >= 0 && static_cast<size_t>(selected_river) < rivers.size() ? static_cast<int>(rivers[static_cast<size_t>(selected_river)])
                                                                                                            : -1;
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
    // The way to a river's left bank at each point of its axis.
    const auto lefts = [](const std::vector<glm::vec2>& points) {
        std::vector<glm::vec2> left(points.size(), glm::vec2(0.0f, 1.0f));
        for (size_t i = 0; i < points.size(); ++i) {
            const glm::vec2 d = points[i + 1 < points.size() ? i + 1 : i] - points[i > 0 ? i - 1 : i];
            if (glm::length(d) > 1e-6f) {
                left[i] = glm::vec2(-d.y, d.x) / glm::length(d);
            }
        }
        return left;
    };
    // A river's axis as the land lays it: the smooth curve through its points (RiverCurvePoint), sampled, with the width
    // and the point it comes after at each sample.
    const auto curve = [](const std::vector<glm::vec2>& points, const std::vector<float>& widths, std::vector<glm::vec2>& at, std::vector<float>& width,
                          std::vector<int>& segment) {
        at.clear();
        width.clear();
        segment.clear();
        for (size_t a = 0; a + 1 < points.size(); ++a) {
            const int steps = std::clamp(static_cast<int>(glm::length(points[a + 1] - points[a]) / 3.0f), 4, 48);
            for (int k = 0; k < steps; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(steps);
                at.push_back(RiverCurvePoint(points, a, t));
                width.push_back(glm::mix(widths[a], widths[a + 1], t));
                segment.push_back(static_cast<int>(a));
            }
        }
        if (!points.empty()) {
            at.push_back(points.back());
            width.push_back(widths.back());
            segment.push_back(static_cast<int>(points.size()) - 2);
        }
    };
    // A river: its axis, and its edges at half its width.
    const auto river_lines = [&](const std::vector<glm::vec2>& points, const std::vector<float>& widths, ImU32 axis_color, ImU32 edge_color, float thickness) {
        std::vector<glm::vec2> at;
        std::vector<float> width;
        std::vector<int> segment;
        curve(points, widths, at, width, segment);
        const std::vector<glm::vec2> left = lefts(at);
        for (size_t a = 0; a + 1 < at.size(); ++a) {
            line(at[a], at[a + 1], axis_color, thickness);
            for (const float side : {1.0f, -1.0f}) {
                line(at[a] + left[a] * (side * 0.5f * width[a]), at[a + 1] + left[a + 1] * (side * 0.5f * width[a + 1]), edge_color, 1.0f);
            }
        }
    };
    const ImU32 outline = IM_COL32(80, 170, 255, 220);
    const ImU32 chosen = IM_COL32(255, 220, 80, 255);
    for (size_t i = 0; i < shapes.size(); ++i) {
        std::vector<glm::vec2> points = shapes[i].points;
        std::vector<float> widths = shapes[i].widths;
        const bool is_selected = static_cast<int>(i) == selected_shape;
        if (is_selected && water_drag_point_ >= 0 && static_cast<size_t>(water_drag_point_) < points.size()) {
            if (water_drag_width_) {
                widths[static_cast<size_t>(water_drag_point_)] = water_drag_place_.x;
            } else {
                points[static_cast<size_t>(water_drag_point_)] = water_drag_place_;
            }
        }
        if (shapes[i].kind == WaterKind::River) {
            river_lines(points, widths, is_selected ? chosen : outline, is_selected ? IM_COL32(255, 220, 80, 140) : IM_COL32(80, 170, 255, 120), is_selected ? 2.5f : 1.5f);
        } else {
            // The outline as the land lays it: straight, or the curve through its points.
            WaterShape shown = shapes[i];
            shown.points = points;
            const std::vector<glm::vec2> path = GetLakeOutline(shown, 3.0f);
            for (size_t a = 0; a < path.size(); ++a) {
                line(path[a], path[(a + 1) % path.size()], is_selected ? chosen : outline, is_selected ? 2.5f : 1.5f);
            }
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
        const float width = land_.GetRiverWidth();
        if (drawing_river) {
            std::vector<glm::vec2> shown = points;
            if (over && !points.empty()) {
                shown.push_back(at);
            }
            river_lines(shown, std::vector<float>(shown.size(), width), chosen, IM_COL32(255, 220, 80, 140), 2.5f);
        } else {
            // A new lake's outline is curved (water.add_lake): the curve through the points and the mouse, closed faintly.
            std::vector<glm::vec2> shown = points;
            if (over && !points.empty()) {
                shown.push_back(at);
            }
            if (shown.size() >= 3) {
                WaterShape lake;
                lake.outline = WaterOutline::Curved;
                lake.points = shown;
                std::vector<int> segments;
                const std::vector<glm::vec2> path = GetLakeOutline(lake, 3.0f, &segments);
                for (size_t a = 0; a < path.size(); ++a) {
                    const bool closing = segments[a] + 1 >= static_cast<int>(shown.size());
                    line(path[a], path[(a + 1) % path.size()], closing ? IM_COL32(255, 220, 80, 110) : chosen, closing ? 1.0f : 2.5f);
                }
            } else {
                for (size_t a = 0; a + 1 < shown.size(); ++a) {
                    line(shown[a], shown[a + 1], chosen, 2.5f);
                }
            }
        }
        ImVec2 first;
        const bool closes = !drawing_river && points.size() >= 3 && to_screen(points.front(), first) && close_to(first, 10.0f);
        for (size_t a = 0; a < points.size(); ++a) {
            ImVec2 dot;
            if (to_screen(points[a], dot)) {
                draw->AddCircleFilled(dot, a == 0 ? (closes ? 8.0f : 6.0f) : 4.0f, chosen);
            }
        }
        // A river's points with their widths, its source first.
        const auto axis = [&points, width]() {
            std::string text;
            for (const glm::vec2& point : points) {
                text += (text.empty() ? "" : " ") + FormatNumber(point.x) + " " + FormatNumber(point.y) + " " + FormatNumber(width);
            }
            return text;
        };
        if (clicked && closes) {
            ui_.Run("water.add_lake", {{"points", FormatPoints(points)}});
        } else if (clicked && over) {
            points.push_back(at);  // a point of the outline or axis being drawn: the water is made when it is ended
        }
        const bool enough = drawing_river ? points.size() >= 2 : points.size() >= 3;
        if (!typing && ImGui::IsKeyPressed(ImGuiKey_Enter, false) && enough) {  // command: water.add_lake, water.add_river
            if (drawing_river) {
                ui_.Run("water.add_river", {{"points", axis()}});
            } else {
                ui_.Run("water.add_lake", {{"points", FormatPoints(points)}});
            }
        } else if (!typing && ImGui::IsKeyPressed(ImGuiKey_Backspace, false) && !points.empty()) {  // view: the outline being drawn loses its last point
            points.pop_back();
        } else if (!typing && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {  // command: water.draw
            ui_.Run("water.draw", {{"on", "0"}});
        }
        took = true;
    } else if (selected_shape >= 0) {
        const WaterShape& shape = shapes[static_cast<size_t>(selected_shape)];
        const bool river = shape.kind == WaterKind::River;
        const std::vector<glm::vec2>& points = shape.points;
        // The way to a river's left bank at each of its points, by the curve's direction there.
        std::vector<glm::vec2> left;
        for (size_t a = 0; river && a < points.size(); ++a) {
            const glm::vec2 before = a > 0 ? RiverCurvePoint(points, a - 1, 0.95f) : points[a];
            const glm::vec2 after = a + 1 < points.size() ? RiverCurvePoint(points, a, 0.05f) : points[a];
            const glm::vec2 d = after - before;
            left.push_back(glm::length(d) > 1e-6f ? glm::vec2(-d.y, d.x) / glm::length(d) : glm::vec2(0.0f, 1.0f));
        }
        const std::string number = std::to_string(river ? selected_river : selected_lake);
        const char* argument = river ? "river" : "lake";
        int hovered_point = -1;
        int hovered_width = -1;
        int hovered_line = -1;
        ImVec2 hovered_at;
        // The point or the width square nearest the mouse within a few pixels: where both are close, the nearer.
        float nearest = 64.0f;  // squared pixels
        std::vector<ImVec2> dots(points.size());
        std::vector<ImVec2> squares(points.size());
        std::vector<bool> dot_shown(points.size(), false);
        std::vector<bool> square_shown(points.size(), false);
        for (size_t a = 0; a < points.size(); ++a) {
            const bool dragged = water_drag_point_ == static_cast<int>(a) && !water_drag_width_;
            dot_shown[a] = to_screen(dragged ? water_drag_place_ : points[a], dots[a]);
            const float half = river ? 0.5f * (water_drag_point_ == static_cast<int>(a) && water_drag_width_ ? water_drag_place_.x : shape.widths[a]) : 0.0f;
            square_shown[a] = river && to_screen(points[a] + left[a] * half, squares[a]);
            if (water_drag_point_ >= 0) {
                continue;
            }
            const auto distance = [&mouse](const ImVec2& at) { return (at.x - mouse.x) * (at.x - mouse.x) + (at.y - mouse.y) * (at.y - mouse.y); };
            if (dot_shown[a] && distance(dots[a]) < nearest) {
                nearest = distance(dots[a]);
                hovered_point = static_cast<int>(a);
                hovered_width = -1;
            }
            if (square_shown[a] && distance(squares[a]) < nearest) {
                nearest = distance(squares[a]);
                hovered_width = static_cast<int>(a);
                hovered_point = -1;
            }
        }
        for (size_t a = 0; a < points.size(); ++a) {
            const bool dragged = water_drag_point_ == static_cast<int>(a) && !water_drag_width_;
            if (dot_shown[a]) {
                draw->AddCircleFilled(dots[a], hovered_point == static_cast<int>(a) || dragged ? 7.0f : 5.0f, chosen);
            }
            if (square_shown[a]) {
                // A river's width: a square on its left edge.
                const float r = hovered_width == static_cast<int>(a) ? 6.0f : 4.0f;
                draw->AddRectFilled(ImVec2(squares[a].x - r, squares[a].y - r), ImVec2(squares[a].x + r, squares[a].y + r), IM_COL32(120, 220, 255, 255));
            }
        }
        if (hovered_point < 0 && hovered_width < 0 && over) {
            // The nearest line within a few pixels: a click adds a point there (a river's: on its curve).
            std::vector<glm::vec2> path = points;
            std::vector<int> segment_of;
            if (river) {
                std::vector<float> widths;
                curve(points, shape.widths, path, widths, segment_of);
            } else {
                path = GetLakeOutline(shape, 3.0f, &segment_of);
                path.push_back(path.front());
                segment_of.push_back(segment_of.back());
            }
            for (size_t a = 0; a + 1 < path.size() && hovered_line < 0; ++a) {
                ImVec2 p;
                ImVec2 q;
                if (!to_screen(path[a], p) || !to_screen(path[a + 1], q)) {
                    continue;
                }
                const glm::vec2 d(q.x - p.x, q.y - p.y);
                const float t = std::clamp(glm::dot(glm::vec2(mouse.x - p.x, mouse.y - p.y), d) / std::max(glm::dot(d, d), 1e-6f), 0.0f, 1.0f);
                const ImVec2 closest(p.x + d.x * t, p.y + d.y * t);
                if (t > 0.0f && t < 1.0f && close_to(closest, 6.0f)) {
                    hovered_line = segment_of[a];
                    hovered_at = closest;
                }
            }
            if (hovered_line >= 0) {
                draw->AddCircle(hovered_at, 6.0f, chosen, 0, 2.0f);
            }
        }
        if (water_drag_point_ >= 0) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                if (over && water_drag_width_) {
                    water_drag_place_.x = std::max(0.5f, 2.0f * glm::length(at - points[static_cast<size_t>(water_drag_point_)]));
                } else if (over) {
                    water_drag_place_ = at;
                }
            } else if (water_drag_width_) {
                ui_.Run("water.set_river_point", {{"river", number}, {"point", std::to_string(water_drag_point_)}, {"width", FormatNumber(water_drag_place_.x)}});
                water_drag_point_ = -1;
            } else {
                if (river) {
                    ui_.Run("water.set_river_point", {{"river", number}, {"point", std::to_string(water_drag_point_)}, {"x", FormatNumber(water_drag_place_.x)},
                                                      {"z", FormatNumber(water_drag_place_.y)}});
                } else {
                    ui_.Run("water.move_point", {{"lake", number}, {"point", std::to_string(water_drag_point_)}, {"x", FormatNumber(water_drag_place_.x)},
                                                 {"z", FormatNumber(water_drag_place_.y)}});
                }
                water_drag_point_ = -1;
            }
            took = true;
        } else if (clicked && hovered_point >= 0 && ImGui::GetIO().KeyCtrl) {
            ui_.Run(river ? "water.remove_river_point" : "water.remove_point", {{argument, number}, {"point", std::to_string(hovered_point)}});
            took = true;
        } else if (clicked && hovered_point >= 0) {
            water_drag_point_ = hovered_point;
            water_drag_width_ = false;
            water_drag_place_ = points[static_cast<size_t>(hovered_point)];
            took = true;
        } else if (clicked && hovered_width >= 0) {
            water_drag_point_ = hovered_width;
            water_drag_width_ = true;
            water_drag_place_ = glm::vec2(shape.widths[static_cast<size_t>(hovered_width)], 0.0f);
            took = true;
        } else if (clicked && hovered_line >= 0) {
            ui_.Run(river ? "water.insert_river_point" : "water.insert_point",
                    {{argument, number}, {"after", std::to_string(hovered_line)}, {"x", FormatNumber(at.x)}, {"z", FormatNumber(at.y)}});
            took = true;
        }
        if (!typing && water_drag_point_ < 0 && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {  // command: water.select
            ui_.Run("water.select", {{"lake", "-1"}, {"river", "-1"}});
        }
    }
    land_.SetHeld(water_drag_point_ >= 0);
    draw->PopClipRect();
    return took;
}

} // namespace poligon

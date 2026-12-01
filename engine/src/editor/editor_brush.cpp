// Brushes on the level's land: the commands, the tab of the Land window, painting in the scene.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

#include "editor_app.h"
#include "json_writer.h"

namespace poligon {

namespace {

using R = CommandResult;

const char* const kKindNames[] = {"raise", "flatten", "smooth", "ground", "clear", "plant"};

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

std::string FormatAmounts(const std::vector<float>& amounts) {
    std::string text;
    for (const float amount : amounts) {
        text += (text.empty() ? "" : " ") + FormatNumber(amount);
    }
    return text;
}

// Whether anything of a level's land can be painted with it.
bool CheckTarget(EditorDocument& document, const LandStroke& stroke, R& result) {
    if (stroke.kind != LandStroke::Kind::Ground) {
        return true;
    }
    std::vector<std::string> layers;
    for (const GroundLayer& layer : document.GetGroundLayers()) {
        layers.push_back(layer.texture);
    }
    if (std::find(layers.begin(), layers.end(), stroke.what) == layers.end()) {
        result.Fail("the land has no ground layer \"" + stroke.what + "\"", layers);
        result.error.argument = "what";
        return false;
    }
    return true;
}

} // namespace

void EditorApp::AddBrushCommands() {
    CommandParameter kind = Argument("kind", "text", "raise (meters, below zero lowers), flatten (to a height), smooth, ground (a layer), clear (plants away), plant (a kind)", true);
    kind.choices.assign(std::begin(kKindNames), std::end(kKindNames));
    CommandParameter some_kind = kind;
    some_kind.required = false;
    some_kind.initial = "as it is";
    const CommandParameter radius = Argument("radius", "number", "meters, 0.5 to 500", false, "10");
    const CommandParameter strength = Argument("strength", "number", "raise: meters in the middle; others 0 to 1", false, "1");
    const CommandParameter falloff = Argument("falloff", "number", "the share of the radius over which it fades, 0 to 1", false, "1");
    const CommandParameter what = Argument("what", "text", "ground: a layer's texture; plant: a kind; clear: a kind, or all", false, "none");
    commands_.Add({"land.stroke", "Paint on the land", "Draws one stroke on the level's land, along a line of points. It is kept in the level's strokes file; only the patches it touches are computed again.",
                   CommandKind::Change,
                   {kind, Argument("points", "text", "x and z in turn, meters of the map (a world position less the land's, land.status)", true), radius, strength, falloff,
                    Argument("height", "number", "flatten: meters", false, "the ground's at the first point"), what,
                    Argument("amounts", "text", "seconds held at each point, as a brush in the scene: strength is then meters per second, or how fast", false, "none: the whole of it along the line")},
                   "", [this](CommandCall& call, R& result) {
                       LandStroke stroke;
                       FindLandStrokeKind(call.Get("kind"), stroke.kind);
                       stroke.radius = static_cast<float>(call.GetNumber("radius", 10.0));
                       stroke.strength = static_cast<float>(call.GetNumber("strength", 1.0));
                       stroke.falloff = static_cast<float>(call.GetNumber("falloff", 1.0));
                       stroke.what = call.Get("what");
                       std::istringstream stream(call.Get("points"));
                       std::vector<float> values;
                       for (std::string word; stream >> word;) {
                           char* end = nullptr;
                           values.push_back(std::strtof(word.c_str(), &end));
                           if (*end != '\0') {
                               result.Fail("\"" + word + "\" is not a number");
                               result.error.argument = "points";
                               return;
                           }
                       }
                       if (values.empty() || values.size() % 2 != 0) {
                           result.Fail("points are x and z in turn");
                           result.error.argument = "points";
                           return;
                       }
                       for (size_t i = 0; i < values.size(); i += 2) {
                           stroke.points.emplace_back(values[i], values[i + 1]);
                       }
                       std::istringstream amounts(call.Get("amounts"));
                       for (std::string word; amounts >> word;) {
                           char* end = nullptr;
                           stroke.amounts.push_back(std::strtof(word.c_str(), &end));
                           if (*end != '\0') {
                               result.Fail("\"" + word + "\" is not a number");
                               result.error.argument = "amounts";
                               return;
                           }
                       }
                       if (document_.GetLevel().world.empty()) {
                           result.Fail("the level has no land (land.add)");
                           return;
                       }
                       if (stroke.kind == LandStroke::Kind::Flatten) {
                           if (!call.Has("height") && land_.GetLand() == nullptr) {
                               result.Fail("no land is shown to take the height from", {"height="});
                               return;
                           }
                           stroke.height = call.Has("height") ? static_cast<float>(call.GetNumber("height"))
                                                              : static_cast<float>(land_.GetLand()->GetHeight(document_.GetLevel().world_origin.x + static_cast<double>(stroke.points[0].x),
                                                                                                                document_.GetLevel().world_origin.z + static_cast<double>(stroke.points[0].y)) -
                                                                                     document_.GetLevel().world_origin.y);
                           call.arguments["height"] = FormatNumber(stroke.height);
                       }
                       const std::string wrong = CheckLandStroke(stroke);
                       if (!wrong.empty()) {
                           result.Fail(wrong);
                           return;
                       }
                       if (!CheckTarget(document_, stroke, result)) {
                           return;
                       }
                       document_.AddStroke(stroke);
                       result.message = std::string("stroke ") + std::to_string(document_.GetStrokes().size() - 1) + ": " + GetLandStrokeName(stroke.kind);
                       result.data = JsonWriter().BeginObject().Key("index").Integer(static_cast<long long>(document_.GetStrokes().size()) - 1).EndObject().GetText();
                   }});
    commands_.Add({"land.strokes", "Strokes", "What was painted on the land, in order, and as its file's text.", CommandKind::Query, {}, "", [this](CommandCall&, R& result) {
                       JsonWriter json;
                       json.BeginObject().Key("strokes").BeginArray();
                       int index = 0;
                       for (const std::shared_ptr<const LandStroke>& stroke : document_.GetStrokes()) {
                           json.BeginObject().Key("index").Integer(index).Key("kind").Text(GetLandStrokeName(stroke->kind)).Key("what").Text(stroke->what);
                           json.Key("radius").Number(static_cast<double>(stroke->radius)).Key("strength").Number(static_cast<double>(stroke->strength));
                           json.Key("falloff").Number(static_cast<double>(stroke->falloff)).Key("points").Text(FormatPoints(stroke->points)).EndObject();
                           result.message += (index++ > 0 ? "\n" : "") + std::string(GetLandStrokeName(stroke->kind)) + (stroke->what.empty() ? "" : " " + stroke->what) + " at " +
                                             FormatNumber(stroke->points[0].x) + " " + FormatNumber(stroke->points[0].y);
                       }
                       json.EndArray().Key("text").Text(WriteLandStrokes(document_.GetStrokes()));
                       if (land_.GetLand() != nullptr) {
                           json.Key("touched_patches").Integer(land_.GetLand()->GetTouchedPatchCount());
                       }
                       result.data = json.EndObject().GetText();
                   }});
    commands_.Add({"land.remove_stroke", "Remove stroke", "Takes one stroke away, the others stay.", CommandKind::Change, {Argument("index", "integer", "its number from land.strokes", true)}, "",
                   [this](CommandCall& call, R& result) {
                       if (!document_.RemoveStroke(static_cast<int>(call.GetNumber("index")))) {
                           result.Fail("there is no stroke " + call.Get("index"));
                           result.error.argument = "index";
                       }
                   }});
    commands_.Add({"land.clear_strokes", "Remove all strokes", "Takes all strokes away: the land is as it was generated.", CommandKind::Change, {}, "", [this](CommandCall&, R&) { document_.ClearStrokes(); }});
    commands_.Add({"land.set_strokes", "Set strokes", "Puts strokes as their file's text in place of those there are.", CommandKind::Change, {Argument("text", "text", "as land.strokes gives it", true)}, "",
                   [this](CommandCall& call, R& result) {
                       std::string error;
                       if (!document_.SetStrokes(call.Get("text"), error)) {
                           result.Fail(error);
                           result.error.argument = "text";
                       }
                   }});
    commands_.Add({"land.brush", "Brush", "The brush a person paints with in the scene; what is left out stays.", CommandKind::View,
                   {Argument("on", "bool", "1: the left mouse button paints", false, "as it is"), some_kind, radius, strength, falloff, what}, "", [this](CommandCall& call, R& result) {
                       LandStroke brush = land_.GetBrush();
                       if (call.Has("kind")) {
                           const LandStroke::Kind before = brush.kind;
                           FindLandStrokeKind(call.Get("kind"), brush.kind);
                           if (before != brush.kind) {
                               brush.what.clear();
                               if ((brush.kind == LandStroke::Kind::Raise) != (before == LandStroke::Kind::Raise)) {
                                   brush.strength = brush.kind == LandStroke::Kind::Raise ? kRaisePerSecond : 0.5f;
                               }
                               const std::vector<GroundLayer> layers = document_.GetGroundLayers();
                               if (brush.kind == LandStroke::Kind::Ground && !layers.empty()) {
                                   brush.what = layers[0].texture;
                               }
                               for (const PlantRule& rule : document_.GetPlantRules()) {
                                   if (brush.kind == LandStroke::Kind::Plant && !rule.is_cover && brush.what.empty()) {
                                       brush.what = rule.kind;
                                   }
                               }
                           }
                       }
                       brush.radius = static_cast<float>(call.GetNumber("radius", static_cast<double>(brush.radius)));
                       brush.strength = static_cast<float>(call.GetNumber("strength", static_cast<double>(brush.strength)));
                       brush.falloff = static_cast<float>(call.GetNumber("falloff", static_cast<double>(brush.falloff)));
                       brush.what = call.Get("what", brush.what);
                       LandStroke tried = brush;
                       tried.points = {glm::vec2(0.0f)};
                       tried.what = tried.what.empty() ? "-" : tried.what;
                       const std::string wrong = CheckLandStroke(tried);
                       if (!wrong.empty()) {
                           result.Fail(wrong);
                           return;
                       }
                       land_.SetBrush(brush, call.GetBool("on", land_.IsBrushOn()));
                   }});
    commands_.Add({"land.brush_toggle", "Brush on or off", "Whether the left mouse button paints on the land in the scene.", CommandKind::View, {}, "B",
                   [this](CommandCall&, R&) { land_.SetBrush(land_.GetBrush(), !land_.IsBrushOn()); }});
    commands_.Add({"land.stop_build", "Stop building", "Stops the land being generated; the one there was stays.", CommandKind::File, {}, "", [this](CommandCall&, R& result) { land_.StopBuild(result); }});
    commands_.Add({"land.cache", "Kept lands", "How much the generated lands kept beside the land's folder take.", CommandKind::Query, {}, "", [this](CommandCall&, R& result) {
                       const double megabytes = static_cast<double>(config_.land_folder.empty() ? 0 : GetLevelLandCacheSize(config_.land_folder)) / 1.0e6;
                       char text[64];
                       std::snprintf(text, sizeof(text), "%.1f MB", megabytes);
                       result.message = text;
                       result.data = JsonWriter().BeginObject().Key("megabytes").Number(megabytes).EndObject().GetText();
                   }});
    commands_.Add({"land.clear_cache", "Delete kept lands", "Deletes the generated lands kept beside the land's folder but for this level's own; they are generated again when they are needed.", CommandKind::File, {}, "",
                   [this](CommandCall&, R& result) {
                       if (config_.land_folder.empty()) {
                           result.Fail("there is no folder of lands");
                           return;
                       }
                       if (land_.IsBuilding()) {
                           result.Fail("a land is being built", {"land.stop_build"});
                           return;
                       }
                       const double megabytes = static_cast<double>(ClearLevelLandCache(document_.GetLevel(), config_.land_folder)) / 1.0e6;
                       char text[64];
                       std::snprintf(text, sizeof(text), "%.1f MB deleted", megabytes);
                       result.message = text;
                       result.data = JsonWriter().BeginObject().Key("megabytes").Number(megabytes).EndObject().GetText();
                   }});
}

// --- The tab of the Land window ---

void EditorLand::BrushTab() {
    const std::string on = IsBrushOn() ? "0" : "1";
    ui_.Button("land.brush", {{"on", on}}, IsBrushOn() ? "stop painting (B)" : "paint (B)");
    if (!land_) {
        ImGui::SameLine();
        ImGui::TextDisabled("no land is shown");
    }
    for (const char* kind : kKindNames) {
        ui_.Selectable("land.brush", {{"kind", kind}, {"on", "1"}}, kind, GetLandStrokeName(brush_.kind) == std::string(kind));
    }
    const auto slider = [&](const char* label, const char* argument, float value, float low, float high) {
        if (ImGui::SliderFloat(label, &value, low, high, "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
            ui_.GetCommands().Run({"land.brush", {{argument, FormatNumber(value)}}, "person", ""});
        }
    };
    ImGui::PushItemWidth(180.0f);
    slider("radius (m)", "radius", brush_.radius, 0.5f, 200.0f);
    if (brush_.kind == LandStroke::Kind::Raise) {
        slider("meters a second (Shift: down)", "strength", brush_.strength, -20.0f, 20.0f);
    } else {
        slider("speed", "strength", brush_.strength, 0.0f, 1.0f);
    }
    slider("falloff", "falloff", brush_.falloff, 0.0f, 1.0f);
    std::vector<std::string> choices;
    if (brush_.kind == LandStroke::Kind::Ground) {
        for (const GroundLayer& layer : document_.GetGroundLayers()) {
            choices.push_back(layer.texture);
        }
    } else if (brush_.kind == LandStroke::Kind::Plant || brush_.kind == LandStroke::Kind::Clear) {
        for (const PlantRule& rule : document_.GetPlantRules()) {
            if (!rule.is_cover && std::find(choices.begin(), choices.end(), rule.kind) == choices.end()) {
                choices.push_back(rule.kind);
            }
        }
        for (const std::string& model : models_) {
            if (brush_.kind == LandStroke::Kind::Plant && std::find(choices.begin(), choices.end(), model) == choices.end()) {
                choices.push_back(model);
            }
        }
    }
    if (!choices.empty() && ImGui::BeginCombo(brush_.kind == LandStroke::Kind::Ground ? "layer" : "kind", brush_.what.empty() ? "everything" : brush_.what.c_str())) {
        if (brush_.kind == LandStroke::Kind::Clear) {
            ui_.Selectable("land.brush", {{"what", ""}}, "everything", brush_.what.empty());
        }
        for (const std::string& choice : choices) {
            ui_.Selectable("land.brush", {{"what", choice}}, choice.c_str(), choice == brush_.what);
        }
        ImGui::EndCombo();
    }
    ImGui::PopItemWidth();
    ImGui::SeparatorText("Strokes");
    const LandStrokes& strokes = document_.GetStrokes();
    ImGui::TextDisabled("%d", static_cast<int>(strokes.size()));
    ImGui::SameLine();
    if (!strokes.empty()) {
        ui_.SmallButton("land.remove_stroke", {{"index", std::to_string(strokes.size() - 1)}}, "remove the last");
        ImGui::SameLine();
        ui_.SmallButton("land.clear_strokes");
    } else {
        ImGui::NewLine();
    }
    ImGui::TextWrapped("Kept in a file of their own beside the level. Water and moisture stay as generated; the far land shows them when the level is opened again.");
}

// The place of the brush in the scene; `place` on the land, when the mouse is over it.
bool EditorLand::Paint(const glm::dvec3* place, bool pressed, bool held, bool inverted, float seconds) {
    if (!IsBrushOn()) {
        return false;
    }
    if (pressed && place != nullptr) {
        painting_ = true;
        live_ = brush_;
        live_.points.clear();
        live_.amounts.clear();
        smooth_time_ = 0.0f;
        if (inverted && live_.kind == LandStroke::Kind::Raise) {
            live_.strength = -live_.strength;
        }
        if (live_.kind == LandStroke::Kind::Flatten) {
            live_.height = static_cast<float>(land_->GetHeight(place->x, place->z) - shown_level_.world_origin.y);
        }
    }
    if (painting_ && place != nullptr && held) {
        const glm::vec2 at(static_cast<float>(place->x - shown_level_.world_origin.x), static_cast<float>(place->z - shown_level_.world_origin.z));
        // It works while it is held: the time goes to where the mouse is, or along the way it went since. A point
        // near the last is the last, held longer; smoothing is done again and again instead.
        float time = std::min(seconds, 0.1f);
        const bool smooth = live_.kind == LandStroke::Kind::Smooth;
        if (smooth) {
            smooth_time_ += time;
            time = smooth_time_ < 0.04f ? 0.0f : smooth_time_;
            smooth_time_ = time > 0.0f ? 0.0f : smooth_time_;
        }
        if (time > 0.0f) {
            const float step = std::max(0.2f, live_.radius * 0.15f);
            const glm::vec2 from = live_.points.empty() ? at : last_place_;
            const int count = std::clamp(static_cast<int>(std::ceil(glm::length(at - from) / step)), 1, 200);
            for (int i = 1; i <= count; ++i) {
                const glm::vec2 here = glm::mix(from, at, static_cast<float>(i) / static_cast<float>(count));
                if (smooth || live_.points.empty() || glm::length(live_.points.back() - here) > step) {
                    live_.points.push_back(here);
                    live_.amounts.push_back(0.0f);
                }
                live_.amounts.back() += time / static_cast<float>(count);
            }
            last_place_ = at;
        }
    }
    if (painting_ && !held) {
        painting_ = false;
        if (!live_.points.empty()) {
            std::map<std::string, std::string> arguments = {{"kind", GetLandStrokeName(live_.kind)}, {"points", FormatPoints(live_.points)}, {"radius", FormatNumber(live_.radius)},
                                                            {"strength", FormatNumber(live_.strength)}, {"falloff", FormatNumber(live_.falloff)}};
            arguments["amounts"] = FormatAmounts(live_.amounts);
            if (live_.kind == LandStroke::Kind::Flatten) {
                arguments["height"] = FormatNumber(live_.height);
            }
            if (!live_.what.empty()) {
                arguments["what"] = live_.what;
            }
            ui_.Run("land.stroke", arguments);
        }
    }
    return true;
}

// The strokes the land shows: the document's, with the one being drawn.
void EditorLand::ShowStrokes() {
    if (!land_) {
        return;
    }
    const LandStrokes wanted = document_.GetStrokes();
    if (painting_) {
        // While it is drawn only the ground follows, every frame.
        if (!live_.points.empty() && live_.what != "-") {
            land_->ShowLive(live_);
            shown_live_ = true;
        }
        return;
    }
    if (wanted != shown_strokes_ || shown_live_) {
        land_->SetStrokes(wanted, true);
        shown_strokes_ = wanted;
        shown_live_ = false;
    }
}

void EditorLand::StopBuild(CommandResult& result) {
    if (build_ != Build::Generating) {
        result.Fail(build_ == Build::None ? "no land is being built" : "the land is being cut into patches: that is done in a moment");
        return;
    }
    stop_ = true;
    result.message = "stopping";
}

} // namespace poligon

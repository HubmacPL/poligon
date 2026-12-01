// Commands on many entities, copy and paste, the ground and the grid, questions about the scene, what is
// drawn over it, and the level check; without a window.
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

#include "level_check.h"
#include "poligon/editor/commands.h"
#include "scene_marks.h"
#include "test_support.h"

namespace {

using test::Expect;

const char* kLevel =
    "poligon-level 1\n"
    "\n"
    "entity ground\n"
    "    Transform.position 0 -0.5 0\n"
    "    Transform.scale 40 1 40\n"
    "    ShapeRenderer\n"
    "    RigidBody\n"
    "    Collider\n"
    "end\n"
    "entity table\n"
    "    Transform.position 5 1 0\n"
    "    Transform.scale 4 2 4\n"
    "    ShapeRenderer\n"
    "    entity cup\n"
    "        Transform.position 0 1 0\n"
    "        Transform.scale 0.05 0.1 0.05\n"
    "        ShapeRenderer\n"
    "    end\n"
    "end\n"
    "entity box_a\n"
    "    Transform.position 5.3 6 0.2\n"
    "    ShapeRenderer\n"
    "    RigidBody.kind Dynamic\n"
    "    Collider\n"
    "end\n"
    "entity box_b\n"
    "    Transform.position -5.2 9 3.1\n"
    "    ShapeRenderer.color 1 0 0 1\n"
    "end\n"
    "entity eye\n"
    "    Transform.position 0 2 12\n"
    "    CameraComponent\n"
    "end\n";

const poligon::PrefabSource kPrefabs = [](const std::string& name, std::string& text) {
    text = "poligon-prefab 1\nentity crate\n    ShapeRenderer.color 0.6 0.4 0.2 1\nend\n";
    return name == "crate";
};

struct Editor {
    poligon::EditorDocument document{poligon::SceneServices{}, kPrefabs};
    poligon::EditorCommands commands{document};
    explicit Editor(const char* level = kLevel) {
        std::string error;
        if (!document.OpenText(level, error)) {
            std::printf("  %s\n", error.c_str());
        }
        Expect(error.empty(), "the level opens");
    }
    bool Run(const std::string& line) {
        const poligon::CommandResult result = commands.Run(line, "ai");
        last = result;
        return result.ok;
    }
    glm::dvec3 Place(const char* path) { return document.GetWorldTransform(document.FindEntity(path)).position; }
    poligon::CommandResult last;
};

bool Near(const glm::dvec3& a, const glm::dvec3& b, double tolerance = 1.0e-5) {
    return glm::length(a - b) < tolerance;
}

void TestMany() {
    Editor editor;
    poligon::EditorDocument& document = editor.document;
    Expect(editor.Run("selection.set entity=\"box_a box_b\"") && document.GetSelectedEntities().size() == 2 && document.IsSelected(document.FindEntity("box_a")), "two are selected");
    Expect(editor.Run("selection.toggle entity=table") && editor.Run("selection.toggle entity=box_a") && document.GetSelectedEntities().size() == 2 &&
               !document.IsSelected(document.FindEntity("box_a")),
           "one more, one less");
    Expect(editor.Run("selection.all") && document.GetSelectedEntities().size() == 5, "all at the top");
    editor.Run("selection.set entity=\"box_a box_b\"");
    Expect(editor.Run("entity.set member=ShapeRenderer.color value=\"0 1 0 1\"") && document.FindEntity("box_a").get<poligon::ShapeRenderer>().color.g == 1.0f &&
               document.FindEntity("box_b").get<poligon::ShapeRenderer>().color.r == 0.0f,
           "a value goes to both");
    Expect(document.GetHistory().size() == 1 && document.GetHistory()[0].commands[0].find("entity=\"box_a box_b\"") != std::string::npos, "recorded with their names");
    Expect(editor.Run("component.add component=Light") && document.FindEntity("box_b").has<poligon::Light>(), "a component goes to both");
    Expect(editor.Run("component.remove component=Light entity=\"box_a box_b\"") && !document.FindEntity("box_a").has<poligon::Light>(), "and is taken from both");

    // Moved and turned in the world, one under another only once.
    const glm::dvec3 cup = editor.Place("table/cup");
    Expect(editor.Run("entity.move entity=\"table table/cup\" by=\"1 0 2\"") && Near(editor.Place("table"), {6.0, 1.0, 2.0}) && Near(editor.Place("table/cup"), cup + glm::dvec3(1.0, 0.0, 2.0)),
           "one that is under another moves once");
    Expect(editor.Run("entity.turn entity=\"box_a box_b\" degrees=180"), "turned about their middle");
    Expect(Near(editor.Place("box_a"), {-5.2, 6.0, 3.1}, 1.0e-4) && Near(editor.Place("box_b"), {5.3, 9.0, 0.2}, 1.0e-4), "they change places");
    Expect(std::abs(std::abs(document.FindEntity("box_a").get<poligon::Transform>().rotation.y) - 1.0f) < 1.0e-4f, "and are turned themselves");

    // Copy and paste.
    editor.Run("selection.set entity=\"table table/cup box_b\"");
    Expect(editor.Run("entity.copy_text") && editor.last.message.find("entity cup") == editor.last.message.rfind("entity cup"), "one under another is copied with it");
    poligon::CommandCall paste;
    paste.name = "entity.paste_text";
    paste.arguments = {{"text", editor.last.message}, {"position", "20 0 0"}};
    const size_t before = document.GetScene().ListEntities().size();
    Expect(editor.commands.Run(paste).ok && document.GetScene().ListEntities().size() == before + 3 && document.GetSelectedEntities().size() == 2, "pasted and selected");
    Expect(Near(editor.Place("table_2"), {20.0, 0.0, 0.0}) && Near(editor.Place("box_b_2") - editor.Place("table_2"), editor.Place("box_b") - editor.Place("table"), 1.0e-4),
           "at the place, as they were to each other");
    Expect(!editor.Run("entity.paste_text text=\"entity x\\n    Nothing.at 1\\nend\\n\"") && document.GetScene().ListEntities().size() == before + 3, "text that does not read makes nothing");
    const std::string child = document.CopyText({document.FindEntity("table/cup")});
    Expect(child.find("Transform.position 6 3 2") != std::string::npos && Near(editor.Place("table/cup"), cup + glm::dvec3(1.0, 0.0, 2.0)), "a child is copied where it is in the world");

    Expect(editor.Run("entity.duplicate entity=\"box_a box_b\"") && document.GetSelectedEntities().size() == 2 && document.FindEntity("box_a_2") && document.FindEntity("box_b_3"), "two are duplicated");
    Expect(editor.Run("entity.delete entity=\"table table/cup\"") && !document.FindEntity("table"), "deleted with what is under it, named too");
    Expect(editor.Run("entity.reparent entity=\"box_a_2 box_b_3\" parent=box_a") && document.FindEntity("box_a/box_b_3"), "two put under another");
    Expect(!editor.Run("entity.move entity=\"box_a nobody\" by=\"1 1 1\"") && editor.last.error.argument == "entity", "one that is not there is an error");

    // All of it again from the record.
    bool complete = false;
    std::string script;
    for (const std::string& line : editor.commands.GetRecord(complete)) {
        script += line + "\n";
    }
    Editor again;
    int failed_line = 0;
    Expect(complete && again.commands.RunScript(script, "script", failed_line).ok && again.document.GetText() == document.GetText(), "run again it gives the same level");
    // Undo brings back what was selected.
    editor.Run("selection.set entity=\"box_a box_b\"");
    editor.Run("entity.move by=\"0 1 0\"");
    editor.Run("selection.clear");
    Expect(editor.Run("history.undo steps=1") && document.GetSelectedEntities().size() == 2, "undo brings back the selection of several");
}

void TestPlaces() {
    Editor editor;
    poligon::EditorDocument& document = editor.document;
    Expect(editor.Run("entity.drop entity=\"box_a box_b\""), "put on the ground");
    Expect(std::abs(editor.Place("box_a").y - 2.5) < 1.0e-3 && std::abs(editor.Place("box_b").y - 0.5) < 1.0e-3, "one on the table, one on the ground");
    Expect(editor.Run("entity.place entity=box_b position=\"5.3 20 0.2\"") && editor.Run("entity.place entity=box_a position=\"5.3 10 0.2\"") && editor.Run("entity.drop entity=\"box_b box_a\""),
           "two over each other");
    Expect(std::abs(editor.Place("box_a").y - 2.5) < 1.0e-3 && std::abs(editor.Place("box_b").y - 3.5) < 1.0e-3, "stay a pile");
    Expect(editor.Run("entity.place entity=box_a position=\"5.3 -40 8\"") && editor.Run("entity.drop entity=box_a") && std::abs(editor.Place("box_a").y - 0.5) < 1.0e-3, "also from under the ground");
    editor.Run("entity.place entity=box_a position=\"1.24 2.26 -3.3\"");
    Expect(editor.Run("entity.snap entity=box_a step=0.5") && Near(editor.Place("box_a"), {1.0, 2.5, -3.5}), "rounded to the grid");
    editor.Run("entity.turn entity=box_a degrees=37");
    Expect(editor.Run("entity.snap entity=box_a step=0.5 degrees=15"), "and its turn to steps");
    const glm::vec3 ahead = document.GetWorldTransform(document.FindEntity("box_a")).GetForward();
    Expect(std::abs(glm::degrees(std::atan2(-ahead.x, -ahead.z)) - 30.0f) < 0.01f, "37 degrees to 30");
    Expect(!editor.Run("entity.snap entity=box_a step=0"), "a step of 0 is none");

    // Questions.
    Expect(editor.Run("entity.find text=RED") && editor.last.message == "none" && editor.Run("entity.find text=box_") && editor.last.message == "box_a\nbox_b", "found by name");
    Expect(editor.Run("entity.find text=dynamic") && editor.last.message == "box_a" && editor.Run("entity.find text=cameracomp") && editor.last.message == "eye", "by value, by component");
    Expect(editor.Run("entity.bounds entity=table") && editor.last.data.find("\"size\":[4,3.") != std::string::npos, "a box around an entity and what is under it");
    Expect(editor.Run("entity.distance entity=eye other=ground") && editor.last.data.find("\"boxes\":2}") != std::string::npos, "a distance");
    Expect(editor.Run("scene.near position=\"0 0 12\" radius=3") && editor.last.message.rfind("eye", 0) == 0 && editor.last.message.find('\n') == std::string::npos, "what is near");
    Expect(editor.Run("scene.near position=\"0 0 0\" radius=100 component=Collider") && editor.last.data.find("box_b") == std::string::npos, "only those with a component");
    Expect(editor.Run("scene.ray from=\"5 30 1\" direction=\"0 -1 0\"") && editor.last.message == "table", "what a ray hits");
    Expect(!editor.Run("scene.ray from=\"0 0 0\" direction=\"0 0 0\""), "a direction is not zero");
    Expect(editor.Run("scene.ground x=5 z=1") && editor.last.data.find("{\"ground\":0,\"highest\":2") == 0, "the ground and the highest thing");
    Expect(editor.Run("scene.statistics") && editor.last.data.find("\"entities\":6") != std::string::npos && editor.last.data.find("\"Collider\":2") != std::string::npos, "the scene in numbers");
}

void TestMarks() {
    Editor editor;
    poligon::EditorDocument& document = editor.document;
    document.UpdateWorldTransforms();
    poligon::Camera camera;
    camera.position = {0.0, 1.5, 12.0};
    camera.target = {0.0, 1.5, 0.0};
    glm::vec2 pixel;
    Expect(poligon::ProjectToPicture(camera, 400, 200, {0.0, 1.5, 0.0}, pixel) && glm::length(pixel - glm::vec2(200.0f, 100.0f)) < 0.01f, "the target is in the middle");
    Expect(poligon::ProjectToPicture(camera, 400, 200, {1.0, 2.5, 0.0}, pixel) && pixel.x > 200.0f && pixel.y < 100.0f, "right is right, up is up");
    Expect(!poligon::ProjectToPicture(camera, 400, 200, {0.0, 1.5, 20.0}, pixel), "behind is not on the picture");
    poligon::MarkSettings settings;
    settings.labels = true;
    poligon::Marks marks = poligon::MakeMarks(document, camera, 400, 200, settings);
    bool table = false;
    for (const poligon::MarkText& text : marks.texts) {
        glm::dvec3 low;
        glm::dvec3 high;
        document.GetWorldBounds(document.FindEntity(text.entity), low, high);
        Expect(poligon::ProjectToPicture(camera, 400, 200, 0.5 * (low + high), pixel) && pixel.x >= text.low.x - 1.0f && pixel.x <= text.high.x + 1.0f, "a label's box holds its entity");
        table = table || text.entity == "table";
    }
    Expect(table, "the table has its name");
    for (size_t i = 0; i < marks.texts.size(); ++i) {
        for (size_t j = i + 1; j < marks.texts.size(); ++j) {
            const glm::vec2 apart = glm::abs(marks.texts[i].position - marks.texts[j].position);
            Expect(apart.y >= 14.0f || apart.x >= 14.0f, "names do not lie on each other");
        }
    }
    settings.labels = false;
    settings.colliders = true;
    marks = poligon::MakeMarks(document, camera, 400, 200, settings);
    Expect(marks.lines.size() > 12 && marks.lines.size() <= 24, "two boxes of 12 lines, less what is behind");
    settings.selected_only = true;
    document.Select(document.FindEntity("box_b"));
    Expect(poligon::MakeMarks(document, camera, 400, 200, settings).lines.empty(), "only those of the selected");
    poligon::Image picture;
    picture.width = 400;
    picture.height = 200;
    picture.pixels.assign(400 * 200 * 4, 0);
    poligon::DrawMarkLines(marks, picture);
    int drawn = 0;
    for (size_t i = 0; i < picture.pixels.size(); i += 4) {
        drawn += picture.pixels[i + 3] != 0 ? 1 : 0;
    }
    Expect(drawn > 200, "lines are drawn into a picture");
    poligon::Marks wild;
    wild.lines.push_back({{-1.0e7f, -3.0e6f}, {2.0e7f, 4.0e6f}, poligon::Color{}});
    wild.lines.push_back({{-50.0f, 10.0f}, {-20.0f, 190.0f}, poligon::Color{}});
    poligon::DrawMarkLines(wild, picture);  // must neither write outside nor take forever
}

bool Has(const std::vector<poligon::LevelProblem>& problems, const char* kind, const char* where, const char* text) {
    for (const poligon::LevelProblem& problem : problems) {
        if (problem.kind == kind && problem.where == where && problem.text.find(text) != std::string::npos) {
            return true;
        }
    }
    std::printf("  not found: %s %s %s\n", kind, where, text);
    return false;
}

void TestCheck() {
    poligon::LevelCheckContext context;
    const std::set<std::string> models = {"rocks/boulder"};
    const std::set<std::string> sounds = {"birds"};
    const std::set<std::string> prefabs = {"crate"};
    context.models = &models;
    context.sounds = &sounds;
    context.prefabs = &prefabs;
    Editor good(
        "poligon-level 1\nobject rocks/boulder 1 2 0 1\nentity ground\n    Transform.position 0 -0.5 0\n    Transform.scale 40 1 40\n    ShapeRenderer\n    RigidBody\n    Collider\nend\n"
        "entity a\n    Transform.position 0 0.5 0\n    ShapeRenderer\n    RigidBody.kind Dynamic\n    Collider\nend\n"
        "entity b\n    Transform.position 0 1.5 0\n    Transform.rotation 0 0.3826834323650898 0 0.9238795325112867\n    ShapeRenderer\n    RigidBody.kind Dynamic\n    Collider\nend\n"
        "entity c\n    prefab crate\n    Transform.position 5 0.5 0\nend\nentity eye\n    CameraComponent\nend\n");
    const std::vector<poligon::LevelProblem> none = poligon::CheckLevel(good.document, context);
    for (const poligon::LevelProblem& problem : none) {
        std::printf("  %s: %s\n", problem.where.c_str(), problem.text.c_str());
    }
    Expect(none.empty(), "a good level has no problems: boxes that touch are not in each other");

    Editor bad(
        "poligon-level 1\nobject rocks/missing 1 2 0 1\nrender_settings nowhere.txt\n"
        "entity model\n    ModelRenderer.model trees/none\n    AttachToJoint\nend\nentity empty\n    ModelRenderer\nend\nentity sound\n    SoundSource.sound wind\nend\n"
        "entity flat\n    Transform.scale 1 0 1\nend\nentity lamp\n    Light.kind Spot\n    Light.inner_angle_degrees 40\n    Light.outer_angle_degrees 20\nend\n"
        "entity far\n    Light.range 99999999\nend\n"
        "entity body\n    RigidBody\nend\nentity shape\n    Collider\nend\nentity parent\n    entity child\n        RigidBody\n        Collider\n    end\nend\n"
        "entity mesh\n    RigidBody\n    Collider.shape Mesh\nend\n"
        "entity a\n    Transform.position 50 0.5 0\n    ShapeRenderer\n    RigidBody.kind Dynamic\n    Collider\nend\n"
        "entity b\n    Transform.position 50 1.2 0\n    Transform.rotation 0 0.3826834323650898 0 0.9238795325112867\n    ShapeRenderer\n    RigidBody\n    Collider\nend\n"
        "entity ball\n    Transform.position 50.9 0.5 0\n    ShapeRenderer\n    RigidBody.kind Dynamic\n    Collider.shape Sphere\nend\n"
        "entity twin_1\n    Transform.position 80 0 0\n    ShapeRenderer\nend\nentity twin_2\n    Transform.position 80 0 0\n    ShapeRenderer\nend\n"
        "entity eye_1\n    CameraComponent\nend\nentity eye_2\n    CameraComponent.near_plane 2000\nend\n");
    bad.document.FindEntity("shape").ensure<poligon::Transform>().position.x = std::numeric_limits<double>::quiet_NaN();
    const std::vector<poligon::LevelProblem> problems = poligon::CheckLevel(bad.document, context);
    Expect(Has(problems, "missing_asset", "model", "trees/none") && Has(problems, "missing_asset", "empty", "no model") && Has(problems, "missing_asset", "sound", "wind") &&
               Has(problems, "missing_asset", "object 0", "rocks/missing"),
           "missing assets");
    Expect(Has(problems, "bad_value", "flat", "scale") && Has(problems, "bad_value", "lamp", "inner") && Has(problems, "bad_value", "far", "out of") &&
               Has(problems, "bad_value", "shape", "Transform.position") && Has(problems, "bad_value", "eye_2", "near plane"),
           "wrong values");
    Expect(Has(problems, "setup", "body", "without a Collider") , "a body without a shape");
    Expect(Has(problems, "setup", "parent/child", "under another") && Has(problems, "setup", "mesh", "without a model") && Has(problems, "setup", "model", "AttachToJoint") &&
               Has(problems, "setup", "level", "2 cameras"),
           "what the scene does nothing with");
    Expect(Has(problems, "overlap", "a", "0.30 m inside b") && Has(problems, "overlap", "a", "0.10 m inside ball") && Has(problems, "overlap", "twin_2", "twin_1"), "bodies in each other, by how much");
    Expect(!problems.empty() && problems.front().is_error && !problems.back().is_error, "errors first");
    const poligon::LevelCheckContext unknown;
    for (const poligon::LevelProblem& problem : poligon::CheckLevel(bad.document, unknown)) {
        Expect(problem.text.find("there is no model") == std::string::npos, "what is not known is not checked");
    }
}

struct Switch {
    poligon::EntityRef lamp;
};

void TestRefs() {
    poligon::EditorDocument document(poligon::SceneServices{}, kPrefabs, [](poligon::Scene& scene) {
        scene.GetWorld().component<Switch>("Switch").member<poligon::EntityRef>("lamp");
        scene.RegisterComponent<Switch>();
        scene.RequireComponent("Switch", "Collider");
        scene.RequireComponent("Collider", "RigidBody");
    });
    poligon::EditorCommands commands(document);
    std::string error;
    Expect(document.OpenText("poligon-level 1\nentity a\nend\nentity b\nend\nentity room\n    entity lamp\n    end\n    entity wall\n        Switch.lamp ../lamp\n    end\nend\n", error), "a level opens");
    poligon::CommandResult last;
    const auto run = [&](const std::string& line) {
        last = commands.Run(line, "ai");
        return last.ok;
    };
    const auto lamp = [&](const char* path) {
        const flecs::entity target = document.FindEntity(path).get<Switch>().lamp.Get(document.GetWorld());
        return target ? document.GetEntityPath(target) : std::string("none");
    };
    const auto problem = [&](const char* kind, const char* where) {
        for (const poligon::LevelProblem& one : poligon::CheckLevel(document, poligon::LevelCheckContext{})) {
            if (one.kind == std::string(kind) && one.where == where) {
                return true;
            }
        }
        return false;
    };
    // What is needed comes along, as one step, and is not taken away before.
    Expect(problem("setup", "room/wall"), "what is missing is found");
    Expect(run("component.add entity=a component=Switch") && document.FindEntity("a").has<poligon::Collider>() && document.FindEntity("a").has<poligon::RigidBody>(), "needed ones are added");
    Expect(document.GetHistory().size() == 1, "in one step");
    Expect(!run("component.remove entity=a component=RigidBody") && last.error.reason.find("Collider") != std::string::npos, "one that is needed stays");
    Expect(!run("component.remove entity=a component=Collider") && last.error.reason.find("Switch") != std::string::npos && !problem("setup", "a"), "and says by what");
    Expect(run("component.add entity=room/wall component=Collider") && document.GetScene().FindMissingComponents(document.FindEntity("room/wall")).empty(), "added by itself");
    Expect(run("component.remove entity=room/wall component=Switch") && run("component.remove entity=room/wall component=Collider") && run("history.undo steps=2"), "in the right order it goes");
    Expect(run("describe name=Switch") && last.data.find("\"requires\":[\"Collider\"]") != std::string::npos && last.data.find("EntityRef") != std::string::npos, "described");

    // References.
    Expect(run("entity.set entity=a member=Switch.lamp value=room/lamp") && lamp("a") == "room/lamp", "set");
    Expect(!run("entity.set entity=a member=Switch.lamp value=room/nothing") && last.error.allowed.size() > 4 && lamp("a") == "room/lamp", "not to nothing; what there is is said");
    Expect(run("entity.rename entity=room name=hall") && lamp("a") == "hall/lamp" && document.GetText().find("Switch.lamp hall/lamp") != std::string::npos, "a new name is followed");
    Expect(run("entity.reparent entity=hall/lamp parent=b") && lamp("a") == "b/lamp" && lamp("hall/wall") == "b/lamp", "and a new parent");
    Expect(run("history.undo steps=1") && lamp("a") == "hall/lamp", "undone");
    Expect(run("entity.duplicate entity=hall") && lamp("hall_2/wall") == "hall_2/lamp" && lamp("hall/wall") == "hall/lamp", "a copy points at its own");
    Expect(run("entity.duplicate entity=hall/wall") && lamp("hall/wall_2") == "hall/lamp", "one copied beside points at the same");
    Expect(run("entity.delete entity=hall/lamp") && lamp("a") == "none" && problem("missing_entity", "a") && problem("missing_entity", "hall/wall"), "deleted: the check says so");
    Expect(run("history.undo steps=1") && lamp("a") == "hall/lamp" && !problem("missing_entity", "a"), "and it is back");
    Expect(document.OpenText("poligon-level 1\nentity a\n    Switch.lamp gone\n    Collider\n    RigidBody\nend\n", error) && problem("missing_entity", "a") &&
               document.GetText().find("Switch.lamp gone") != std::string::npos,
           "one a level names wrongly is kept and found");
}

} // namespace

int main() {
    TestRefs();
    TestMany();
    TestPlaces();
    TestMarks();
    TestCheck();
    return test::ExitCode();
}

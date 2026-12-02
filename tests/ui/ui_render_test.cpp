// A game's user interface on RmlUi, drawn by the renderer without a window, on either backend:
// - boxes cover their pixels; half-transparent white over black is 188 (premultiplied, blended in linear light);
// - text is drawn; "@key" texts are translated; sizes in dp follow the picture's height;
// - the pointer, clicks and moving between elements come from the input's actions, so a recording of them
//   replayed into another user interface gives the same elements, focus and values;
// - an animation moves by game time (Update's), not by the clock;
// - a data model shows and takes the game's values; a document read again after its file changed;
// - ClickElement and DumpElements for agents; a game's element class is put back when the UI goes.
// Usage: ui_render_test d3d12|vulkan OUTPUT_FOLDER
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include <RmlUi/Core.h>

#include "poligon/core/input.h"
#include "poligon/render/renderer.h"
#include "poligon/ui/ui.h"
#include "test_support.h"

namespace fs = std::filesystem;

namespace {

using test::Expect;

const std::uint8_t* PixelAt(const poligon::Image& image, int x, int y) {
    return &image.pixels[(static_cast<size_t>(y) * static_cast<size_t>(image.width) + static_cast<size_t>(x)) * 4];
}

bool Contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

const char* kStyle = R"(
body { display: block; width: 100%; height: 100%; font-family: Arial; font-size: 14px; color: #ffffff; }
div, button, p { display: block; }
#solid { position: absolute; left: 10px; top: 10px; width: 40px; height: 20px; background-color: #ff0000; }
#veil { position: absolute; left: 60px; top: 10px; width: 20px; height: 20px; background-color: rgba(255, 255, 255, 50%); }
#scaled { position: absolute; left: 0px; top: 100px; width: 540dp; height: 10px; }
#grow { position: absolute; left: 0px; top: 120px; height: 4px; width: 0px; background-color: #00ff00; animation: 2s linear 1 grow; }
@keyframes grow { from { width: 0px; } to { width: 200px; } }
button { position: absolute; width: 80px; height: 24px; background-color: #303030; nav: auto; tab-index: auto; focus: auto; }
button:focus { background-color: #4040a0; }
#ok { left: 100px; top: 40px; }
#cancel { left: 100px; top: 70px; }
input.checkbox { position: absolute; left: 200px; top: 40px; width: 16px; height: 16px; background-color: #808080; nav: auto; tab-index: auto; }
input.checkbox:checked { background-color: #ffff00; }
#volume { position: absolute; left: 200px; top: 70px; }
)";

const char* kDocument = R"(<rml>
<head><link type="text/rcss" href="ui_test.rcss"/></head>
<body data-model="settings">
<div id="solid"></div>
<div id="veil"></div>
<div id="scaled"></div>
<div id="grow"></div>
<button id="ok">@menu.ok</button>
<button id="cancel">Cancel</button>
<input type="checkbox" id="sound" data-checked="sound"/>
<p id="volume">volume {{volume}}</p>
</body>
</rml>
)";

struct Clicks final : Rml::EventListener {
    int ok = 0;
    int cancel = 0;
    void ProcessEvent(Rml::Event& event) override {
        const std::string id = event.GetCurrentElement()->GetId();
        ok += id == "ok" ? 1 : 0;
        cancel += id == "cancel" ? 1 : 0;
    }
};

// A user interface with the test's document, its data model and click counters.
struct Menu {
    poligon::UserInterface ui;
    Rml::ElementDocument* document = nullptr;
    Clicks clicks;
    bool sound = false;
    int volume = 7;
    Menu(poligon::Renderer& renderer, const fs::path& folder, const char* name, const char* font) : ui(renderer, poligon::UiConfig{name, folder.string(), 1080.0f}) {
        std::string error;
        if (!ui.LoadFont(font, true, error)) {
            std::printf("FAIL: %s\n", error.c_str());
            ++test::failure_count;
        }
        Rml::DataModelConstructor model = ui.GetContext()->CreateDataModel("settings");
        model.Bind("sound", &sound);
        model.Bind("volume", &volume);
        ui.SetTranslation("menu.ok", "Fine");
        document = ui.LoadDocument("ui_test.rml", error);
        if (document == nullptr) {
            std::printf("FAIL: %s\n", error.c_str());
            ++test::failure_count;
            return;
        }
        document->GetElementById("ok")->AddEventListener(Rml::EventId::Click, &clicks);
        document->GetElementById("cancel")->AddEventListener(Rml::EventId::Click, &clicks);
        document->Show();
        ui.Update(0.0);
    }
};

// A scripted session: the pointer to the box and click, Down to move from "ok" to "cancel" and accept.
poligon::InputDeviceState Scripted(int tick) {
    poligon::InputDeviceState state;
    state.mouse_x = tick < 10 ? 208.0f : 140.0f;
    state.mouse_y = tick < 10 ? 48.0f : 52.0f;
    state.mouse_buttons[static_cast<int>(poligon::MouseButton::Left)] = tick == 3 || tick == 12;  // the box; then "ok"
    state.gamepads[0].connected = true;
    state.gamepads[0].buttons[static_cast<int>(poligon::GamepadButton::DpadDown)] = tick == 20;
    state.gamepads[0].buttons[static_cast<int>(poligon::GamepadButton::South)] = tick == 25;
    return state;
}

} // namespace

int main(int argc, char** argv) {
    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 3 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 3 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: ui_render_test d3d12|vulkan OUTPUT_FOLDER\n");
        return 2;
    }
    const char* font = "C:/Windows/Fonts/arial.ttf";
    if (!fs::exists(font)) {
        std::printf("skipped: no %s on this machine\n", font);
        return 0;
    }
    const fs::path folder = fs::path(argv[2]) / (std::string("ui_render_test_") + argv[1]);
    fs::create_directories(folder);
    std::ofstream(folder / "ui_test.rcss", std::ios::binary) << kStyle;
    std::ofstream(folder / "ui_test.rml", std::ios::binary) << kDocument;

    poligon::RendererConfig config;
    config.width = 320;
    config.height = 180;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post.tone_mapping = poligon::ToneMapping::None;
    poligon::Renderer renderer(config);
    std::string error;
    poligon::Image frame;

    {
        Menu menu(renderer, folder, "first", font);
        Expect(!menu.ui.LoadFont("no_such_font.ttf", false, error) && Contains(error, "no_such_font"), "a missing font is named");
        Expect(menu.ui.LoadDocument("nothing.rml", error) == nullptr && Contains(error, "nothing.rml"), "a missing document is named");
        menu.ui.Update(0.0);

        // Drawn.
        renderer.BeginFrame(poligon::Camera{}, poligon::DirectionalLight{});
        menu.ui.Draw();
        renderer.EndFrame();
        renderer.CaptureFrame(frame);
        poligon::SaveImageToPng((folder / "ui.png").string().c_str(), frame);
        const std::uint8_t* red = PixelAt(frame, 30, 20);
        const std::uint8_t* veil = PixelAt(frame, 70, 20);
        const std::uint8_t* outside = PixelAt(frame, 5, 5);
        std::printf("  red %d %d %d, veil %d, outside %d\n", red[0], red[1], red[2], veil[0], outside[0]);
        Expect(red[0] == 255 && red[1] == 0 && red[2] == 0, "a box covers its pixels in its color");
        Expect(outside[0] == 0 && PixelAt(frame, 50, 20)[0] == 0 && PixelAt(frame, 9, 20)[0] == 0, "and none outside it");
        Expect(std::abs(static_cast<int>(veil[0]) - 188) <= 1, "half-transparent white over black is 188: blended in linear light");
        int lit = 0;
        for (int y = 40; y < 64; ++y) {
            for (int x = 100; x < 180; ++x) {
                lit += PixelAt(frame, x, y)[0] > 200 ? 1 : 0;
            }
        }
        Expect(lit > 20, "the button's text is drawn");

        const std::string elements = menu.ui.DumpElements();
        Expect(Contains(elements, "button #ok box 100 40 80 24") && Contains(elements, "\"Fine\""), "the tree as text, with the translated text");
        Expect(Contains(elements, "div #scaled box 0 100 90 10"), "540 dp at 180 pixels of 1080 is 90 pixels");
        Expect(Contains(elements, "\"volume 7\""), "the data model's value is shown");

        // Animation by game time: 30 ticks of 1/60 s (RmlUi takes at most 0.1 s a step).
        for (int tick = 0; tick < 30; ++tick) {
            menu.ui.Update(1.0 / 60.0);
        }
        const std::string after_half = menu.ui.DumpElements();
        Expect(Contains(after_half, "div #grow box 0 120 50 4"), "half a second of game time: a quarter of the way");

        // ClickElement for agents.
        Expect(menu.ui.ClickElement("cancel", error) && menu.clicks.cancel == 1, "an element clicked by its id");
        Expect(!menu.ui.ClickElement("nowhere", error) && Contains(error, "nowhere"), "an id that is not there");

        // Read again after the file changed.
        std::string changed = kDocument;
        changed.replace(changed.find("Cancel"), 6, "Back");
        std::ofstream(folder / "ui_test.rml", std::ios::binary) << changed;
        Expect(menu.ui.ReloadDocuments(error) && Contains(menu.ui.DumpElements(), "\"Back\""), "a document read again after its file changed");
        std::ofstream(folder / "ui_test.rml", std::ios::binary) << kDocument;

    }
    {
        // A game's element class goes back when its UI goes (another keeps RmlUi running, as the editor's does).
        poligon::UserInterface keeper(renderer, poligon::UiConfig{"keeper", folder.string(), 1080.0f});
        Rml::ElementInstancer* before = Rml::Factory::GetElementInstancer("gauge");
        static Rml::ElementInstancerGeneric<Rml::Element> gauge;
        {
            poligon::UserInterface game(renderer, poligon::UiConfig{"game", folder.string(), 1080.0f});
            game.RegisterElement("gauge", &gauge);
            Expect(Rml::Factory::GetElementInstancer("gauge") == &gauge, "a game's element class is registered");
        }
        Expect(Rml::Factory::GetElementInstancer("gauge") == before, "and put back when its UI goes");
    }

    // Input through actions, recorded and replayed.
    const std::string recording = (folder / "ui_input.txt").string();
    std::string recorded_elements;
    {
        Menu menu(renderer, folder, "recorded", font);
        poligon::Input input;
        const poligon::UiActions actions = poligon::AddUiActions(input);
        input.UseManualDevices();
        Expect(input.StartRecording(recording.c_str(), 60, error), "the menu's input is recorded");
        menu.document->GetElementById("ok")->Focus();
        for (int tick = 0; tick < 30; ++tick) {
            input.SetDeviceState(Scripted(tick));
            input.AdvanceTick(tick);
            menu.ui.Update(input, actions, 1.0 / 60.0);
            if (tick == 15) {
                Expect(menu.sound && menu.clicks.ok == 1, "a click on the box ticks it (the game's value follows), a click on \"ok\" clicks it");
                Expect(menu.ui.IsPointerOverElement(), "the pointer over a button: the game leaves the click to the menu");
                menu.document->GetElementById("ok")->Focus();
            }
        }
        input.FinishRecording();
        Expect(menu.clicks.cancel == 1 && menu.clicks.ok == 1, "Down on the pad moved from \"ok\" to \"cancel\", South clicked it");
        recorded_elements = menu.ui.DumpElements();
    }
    {
        Menu menu(renderer, folder, "replayed", font);
        poligon::Input input;
        const poligon::UiActions actions = poligon::AddUiActions(input);
        Expect(input.StartReplay(recording.c_str(), 60, error), "the recording replays");
        menu.document->GetElementById("ok")->Focus();
        for (int tick = 0; tick < 30; ++tick) {
            input.AdvanceTick(tick);
            menu.ui.Update(input, actions, 1.0 / 60.0);
            if (tick == 15) {
                menu.document->GetElementById("ok")->Focus();
            }
        }
        Expect(menu.sound && menu.clicks.ok == 1 && menu.clicks.cancel == 1, "the replay clicks the same");
        Expect(menu.ui.DumpElements() == recorded_elements, "and leaves the same elements, focus and values");
    }
    return test::ExitCode();
}

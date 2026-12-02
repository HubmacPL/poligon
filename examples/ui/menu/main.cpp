// Example: a game's user interface on RmlUi (poligon/ui/ui.h): a HUD that shows the game's values, and a
// settings menu (graphics quality, master, music and effects volume) opened with Escape or the pad's East,
// used with the mouse or with the pad (the cross or left stick to move, South to choose, left and right on a
// slider). Its documents, style and texts are in ui/ beside this file; --language pl takes the Polish texts.
// The settings are a singleton component, so they are in the state dump and a replay changes them the same.
//
//     example_menu --headless --ticks 200 --replay menu_walkthrough.txt --dump-frame menu.png
#include <cstdio>
#include <string>

#include <RmlUi/Core.h>

#include "poligon/audio/audio.h"
#include "poligon/render/graphics_quality.h"
#include "poligon/scene/application.h"

namespace {

// What the menu sets, as the game keeps it: in the world, so it is in the state dump.
struct Settings {
    int quality = 1;  // GraphicsPreset: low, medium, high, ultra
    int master_volume = 100;
    int music_volume = 80;
    int effects_volume = 100;
    bool menu_open = false;
};

class MenuGame : public poligon::Application {
public:
    void OnCreateWorld() override {
        GetWorld().component<Settings>("Settings")
            .member("quality", &Settings::quality)
            .member("master_volume", &Settings::master_volume)
            .member("music_volume", &Settings::music_volume)
            .member("effects_volume", &Settings::effects_volume)
            .member("menu_open", &Settings::menu_open);
        GetWorld().set<Settings>({});
    }

    void OnStart() override {
        poligon::UserInterface* ui = GetUi();
        std::string error;
        const auto language = GetOptions().extra.find("language");
        const std::string texts = language != GetOptions().extra.end() && language->second == "pl" ? "pl.txt" : "en.txt";
        if (!ui->LoadFont("C:/Windows/Fonts/arial.ttf", true, error) || !ui->LoadTranslations(texts, error)) {
            std::fprintf(stderr, "example_menu: %s\n", error.c_str());
        }
        // The values the documents show and change, and what their buttons call.
        Rml::DataModelConstructor model = ui->GetContext()->CreateDataModel("game");
        model.Bind("health", &health_);
        model.Bind("heading", &heading_);
        model.Bind("quality", &quality_name_);
        model.Bind("master_volume", &settings_.master_volume);
        model.Bind("music_volume", &settings_.music_volume);
        model.Bind("effects_volume", &settings_.effects_volume);
        model.BindEventCallback("set_quality", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& arguments) {
            poligon::GraphicsPreset preset = poligon::GraphicsPreset::Medium;
            if (!arguments.empty() && poligon::ParseGraphicsPreset(arguments[0].Get<Rml::String>().c_str(), preset)) {
                settings_.quality = static_cast<int>(preset);
            }
        });
        model.BindEventCallback("resume", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { close_ = true; });
        model_ = model.GetModelHandle();
        hud_ = ui->LoadDocument("hud.rml", error);
        menu_ = ui->LoadDocument("menu.rml", error);
        if (hud_ == nullptr || menu_ == nullptr) {
            std::fprintf(stderr, "example_menu: %s\n", error.c_str());
            Quit();
            return;
        }
        hud_->Show();
    }

    void OnTick(const poligon::TickInfo& tick) override {
        if (menu_ == nullptr) {
            return;
        }
        // Back (Escape, the pad's East) opens and closes the menu; "Back to the game" closes it.
        if (GetInput().WasPressed(GetUiActions().back) || close_) {
            settings_.menu_open = !settings_.menu_open && !close_;
            close_ = false;
            if (settings_.menu_open) {
                menu_->Show();
                menu_->GetElementById("quality-low")->Focus();  // so that the pad has somewhere to start
            } else {
                menu_->Hide();
            }
        }
        // The game's own values for the HUD.
        health_ = std::max(40, 100 - static_cast<int>(tick.time_seconds * 10.0));
        heading_ = static_cast<int>(tick.tick_index * 3) % 360;
        quality_name_ = poligon::GetGraphicsPresetName(static_cast<poligon::GraphicsPreset>(settings_.quality));
        model_.DirtyAllVariables();
        // What the menu set, into the world and into the engine.
        GetWorld().set<Settings>(settings_);
        GetRenderSettings().quality = poligon::GetGraphicsPreset(static_cast<poligon::GraphicsPreset>(settings_.quality));
        GetAudio().SetMasterVolume(static_cast<float>(settings_.master_volume) / 100.0f);
        GetAudio().SetGroupVolume(poligon::SoundGroup::Music, static_cast<float>(settings_.music_volume) / 100.0f);
        GetAudio().SetGroupVolume(poligon::SoundGroup::Effects, static_cast<float>(settings_.effects_volume) / 100.0f);
    }

    void OnShutdown() override {
        std::printf("quality=%s master=%d music=%d effects=%d menu_open=%d\n",
                    poligon::GetGraphicsPresetName(static_cast<poligon::GraphicsPreset>(settings_.quality)), settings_.master_volume,
                    settings_.music_volume, settings_.effects_volume, settings_.menu_open ? 1 : 0);
        if (GetUi() != nullptr) {
            std::printf("%s", GetUi()->DumpElements().c_str());
        }
    }

private:
    Settings settings_;
    int health_ = 100;
    int heading_ = 0;
    Rml::String quality_name_ = "medium";
    bool close_ = false;
    Rml::DataModelHandle model_;
    Rml::ElementDocument* hud_ = nullptr;
    Rml::ElementDocument* menu_ = nullptr;
};

} // namespace

int main(int argc, char** argv) {
    poligon::ApplicationConfig config;
    config.name = "example_menu";
    config.ui_folder = POLIGON_EXAMPLE_FOLDER "/ui";
    config.options.push_back({"language", true});
    MenuGame game;
    return poligon::RunApplication(game, config, argc, argv);
}

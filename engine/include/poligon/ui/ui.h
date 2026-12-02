#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "poligon/core/input.h"

namespace Rml {
class Context;
class Element;
class ElementDocument;
class ElementInstancer;
} // namespace Rml

namespace poligon {

class Renderer;

// A game's user interface (HUD, menus) on RmlUi 6.3 (MIT): documents in RML (like HTML) styled by RCSS (like
// CSS), drawn by the renderer over the finished picture (Renderer::DrawGeometry2D), driven by the game's
// recorded input and its game time. The game uses RmlUi directly, as it uses flecs: GetContext() gives the
// Rml::Context, its documents, data models (values the game shows and changes) and events. See
// docs/en/ui.md.
//
//     poligon::UserInterface ui(renderer, config);
//     ui.LoadFont("C:/Windows/Fonts/arial.ttf", true, error);
//     Rml::ElementDocument* menu = ui.LoadDocument("menu.rml", error);
//     menu->Show();
//     // every tick, with the actions of AddUiActions:
//     ui.Update(input, ui_actions, tick.delta_seconds);
//     // every frame, between BeginFrame and EndFrame:
//     ui.Draw();

struct UiConfig {
    // The Rml context's name (unique in the program).
    std::string name = "game";
    // Where documents, styles, pictures and fonts named by a relative path are read.
    std::string folder;
    // Sizes in "dp" scale with the picture's height: 1 dp is height / reference_height pixels, so a
    // menu laid out at 1080 pixels looks the same at any resolution. Plain "px" stay pixels.
    float reference_height = 1080.0f;
};

// The actions a user interface reads, added to the game's Input with bindings of their own (the game may
// bind more to them): the pointer where the cursor is (mouse_position), click (left mouse button, the pad's
// South), scroll (the wheel), up, down, left, right (arrow keys, the pad's cross and left stick) to move
// between elements, accept (Enter, the pad's South) and back (Escape, the pad's East). Being actions, they
// are recorded and replayed: a replay clicks the same buttons.
struct UiActions {
    InputAction pointer_x;
    InputAction pointer_y;
    InputAction click;
    InputAction scroll;
    InputAction up;
    InputAction down;
    InputAction left;
    InputAction right;
    InputAction accept;
    InputAction back;
};
UiActions AddUiActions(Input& input);

class UserInterface {
public:
    UserInterface(Renderer& renderer, const UiConfig& config);
    ~UserInterface();
    UserInterface(const UserInterface&) = delete;
    UserInterface& operator=(const UserInterface&) = delete;

    Rml::Context* GetContext();

    // A TrueType or OpenType font, for every document; `fallback`: its glyphs stand in for those others lack.
    bool LoadFont(const std::string& path, bool fallback, std::string& error);
    // A document (path relative to UiConfig::folder), not shown yet (Rml::ElementDocument::Show).
    Rml::ElementDocument* LoadDocument(const std::string& path, std::string& error);
    // Closes every document (not those of RmlUi's debugger).
    void CloseDocuments();
    // Reads every loaded document's file again, with its styles, showing those that were shown: after a
    // file was changed (the editor does this when one is saved).
    bool ReloadDocuments(std::string& error);

    // Translations: lines "key = text" ('#' starts a comment). A text in a document that is "@key" is
    // replaced by the key's text when the document is loaded (load the translations first; ReloadDocuments
    // after changing the language).
    bool LoadTranslations(const std::string& path, std::string& error);
    void SetTranslation(const std::string& key, const std::string& text);

    // Every tick: the actions' values become the pointer's moves, clicks, scrolling and moving between
    // elements; animations and transitions move on by `delta_seconds` of game time.
    void Update(const Input& input, const UiActions& actions, double delta_seconds);
    // The same without input (a HUD that only shows).
    void Update(double delta_seconds);
    // Before Renderer::BeginFrame, when documents were shown or changed after Update (Application calls it
    // every frame): lays them out and makes the textures drawing will need, which cannot be made in a frame.
    void PrepareDraw();
    // Between Renderer::BeginFrame and EndFrame: draws every shown document over the picture.
    void Draw();

    // The size of the picture it is drawn on, in pixels: by default the renderer's (GetWidth, GetHeight);
    // another for a render target of another size (the editor's preview). 0 0: the renderer's again.
    void SetPictureSize(int width, int height);

    // Whether the pointer is over an element of a shown document: the game then leaves the click to it.
    bool IsPointerOverElement() const;

    // --- For agents and tests ---
    // Every element of the shown documents, one a line, indented by depth: tag, id, classes, box in pixels
    // (x y width height), and its own text.
    std::string DumpElements() const;
    // Clicks the element with this id as the pointer would (mousedown, mouseup, click), at once.
    bool ClickElement(const std::string& id, std::string& error);

    // --- A game's own elements, through its code (a DLL the editor exchanges) ---
    // Registers an element class for a tag. The UI remembers it and puts the plain element back for the
    // tag when it is destroyed, so no pointer into a game's DLL is left in RmlUi when the DLL goes.
    void RegisterElement(const std::string& tag, Rml::ElementInstancer* instancer);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace poligon

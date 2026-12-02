# User interface

A game's HUD and menus on **RmlUi 6.3** (MIT; documents in RML, like HTML, styled by RCSS, like CSS), with FreeType 2.14.3 (the FreeType License, chosen over its GPLv2) for fonts: the author's decision of 2026-12-02, over a system of our own. It is drawn by the renderer over the finished picture, driven by the game's recorded input and its game time, and used directly by the game, as flecs is: `UserInterface::GetContext()` gives the `Rml::Context`, its documents, data models and events.

Header: `poligon/ui/ui.h`. Library: `poligon_ui` (area `ui`, on `core` and `render`; `poligon_scene` uses it). Example: `examples/ui/menu`. Tests: `ui_render_test` (both backends), the `ui.` and `play.ui` lines of `editor_build_headless` and `editor_build_window`, `example_menu`.

## Use

```cpp
poligon::UserInterface ui(renderer, poligon::UiConfig{"game", "data/ui", 1080.0f});
ui.LoadFont("data/ui/fonts/MyFont.ttf", true, error);
ui.LoadTranslations("en.txt", error);
Rml::DataModelConstructor model = ui.GetContext()->CreateDataModel("game");  // values shown and changed
model.Bind("health", &health);
Rml::ElementDocument* hud = ui.LoadDocument("hud.rml", error);
hud->Show();
// every tick: ui.Update(input, actions, tick.delta_seconds);
// every frame, before BeginFrame: ui.PrepareDraw(); between BeginFrame and EndFrame: ui.Draw();
```

With `Application` all of it is done: a game whose `ApplicationConfig::ui_folder` (a project's `ui` folder) is there gets a `UserInterface` (`GetUi()`), its actions are added before `OnSetUpInput`, it takes the input every tick before `OnTick` and is drawn every frame after `OnDraw`; Escape is then the interface's "back" and does not end the game.

- **Drawing**: RmlUi's geometry goes to `Renderer::CreateGeometry2D` and `DrawGeometry2D` (in the overlay pass, after tone mapping and before the debug windows, in the order of the other 2D calls; [rendering.md](rendering.md), 2D and text): colors premultiplied by alpha as RmlUi gives them, textures read as they are, the result blended in linear light (half-transparent white over black is 188, as `DrawRect`'s). Scissor rectangles and transforms (rotated or scaled elements) are drawn. Textures (RmlUi's glyph pictures and images) can only be made outside a frame, so `Update` and `PrepareDraw` run RmlUi's drawing once without drawing to make them; `Draw` then only draws.
- **Size and scaling**: the context has the picture's size; sizes in `dp` scale with its height (1 dp is height / `reference_height` pixels, 1080 by default), so a menu laid out at 1080 pixels looks the same at 720 or 2160; `px` stay pixels. `SetPictureSize` for a render target of another size.
- **Input**: `AddUiActions(input)` adds the actions the interface reads, with bindings: `ui_pointer_x`, `ui_pointer_y` (where the cursor is: `Input::BindMousePosition`), `ui_click` (left mouse button), `ui_scroll` (the wheel: `BindMouseWheel`), `ui_up`, `ui_down`, `ui_left`, `ui_right` (arrow keys, the pad's cross and left stick), `ui_accept` (Enter, the pad's South), `ui_back` (Escape, the pad's East). `Update(input, actions, dt)` turns them into RmlUi's pointer moves, clicks, scrolling and moves between elements (RCSS `nav: auto`; `tab-index: auto` and `focus: auto` make an element focusable); accept clicks what has the focus (a button, a box to tick), left and right move a slider that has it. Being actions, they are recorded and replayed: a replay clicks the same buttons, `ui_render_test` and `example_menu` check it. `IsPointerOverElement` tells the game to leave a click to the interface (an element with `pointer-events: none`, a HUD, lets it through).
- **Time**: animations and transitions move by `Update`'s game time (RmlUi's system interface gives it), never by the clock, so replays animate alike. RmlUi takes at most 0.1 s a step.
- **Translations**: `LoadTranslations` reads lines `key = text`; every `@key` in a document's text becomes its text when the document is loaded (`@hud.health {{health}}` too). Change the language: load the other file and `ReloadDocuments`.
- **Data binding**: RmlUi's data models (`data-model`, `{{value}}`, `data-value`, `data-class-...`, `data-event-click="name(args)"` with `BindEventCallback`): the game exposes values and actions, the documents show and change them. Values the game changes itself: `DirtyVariable` or `DirtyAllVariables` on the model's handle.
- **Hot reload**: a game's own element classes go through `RegisterElement(tag, instancer)`, which the interface remembers and puts back when it is destroyed: in the editor a game's interface goes with its session before its DLL is exchanged, so nothing in RmlUi points into the old DLL (the editor's preview keeps RmlUi running meanwhile). Data models and event listeners belong to the context and go with it.
- **For agents**: a headless run's `--dump-frame` has the interface in it; `DumpElements()` is every shown element as a line (tag, id, classes, `:focus`, `:checked`, its box in pixels, its text); `ClickElement(id)` clicks one as the pointer would. In the editor: `play.ui`, `play.ui_click id=`, and for a document of the project, `ui.preview`, `ui.elements`, `ui.picture` ([editor.md](editor.md)).
- **RmlUi's debugger** (its elements, their styles and events, over the document) is linked by the editor alone (`ui.debugger on=1` over the preview), so a released game has neither it nor its font (Courier Prime, SIL Open Font License, allowed for fonts on 2026-12-02).

## Simplifications (named)

- Of RmlUi 6's effects, clipping masks (rounded `overflow: hidden`), filters (`filter`, `backdrop-filter`: blur, drop shadow), layers and shaders (gradients as `decorator: linear-gradient`, box shadows) are not drawn: they need a stencil buffer, layers to render into and shaders of their own in the overlay pass. Without them RmlUi draws the rest (it leaves those out); each would be a piece of work of its own when a game needs it.
- Text typed into text fields is not an action, so it is neither recorded nor given to the interface: menus of buttons, boxes, sliders and lists only.
- Documents, styles and fonts are read from folders (the game's ui folder; in a release beside the program, like levels), not from the cooked assets or the archive.
- The pointer is the mouse's place in the window, which is the picture's when they have the same size (as in a game without a render target of its own); a resized window with another picture size would need its position scaled.
- Keys moving between elements act on the tick they are pressed; holding one does not repeat.

## The example

`examples/ui/menu` (`example_menu`): a HUD (health as a bar and a number, the heading, from the game's values through a data model) and a settings menu (graphics quality Low to Ultra, master, music and effects volume), opened with Escape or the pad's East and used with the mouse or the pad; `--language pl` takes the Polish texts. The settings are a singleton component, so they are in the state dump. Its check replays `menu_walkthrough.txt` (the pad: open, right twice, choose High, down, left twice, down, right once) headless and must end with `quality=high master=80 music=90 effects=100 menu_open=1`; the picture is `example_menu.png`.

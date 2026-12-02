# Interfejs gry

HUD i menu gry na **RmlUi 6.3** (MIT; dokumenty w RML, jak HTML, stylowane przez RCSS, jak CSS), z FreeType 2.14.3 (licencja FreeType, wybrana zamiast jej GPLv2) do czcionek: decyzja autora z 2026-12-02, zamiast systemu własnego. Rysuje go renderer na gotowym obrazie, napędza nagrywane wejście gry i jej czas, a gra używa go wprost, jak flecs: `UserInterface::GetContext()` daje `Rml::Context`, jego dokumenty, modele danych i zdarzenia.

Nagłówek: `poligon/ui/ui.h`. Biblioteka: `poligon_ui` (obszar `ui`, na `core` i `render`; używa go `poligon_scene`). Przykład: `examples/ui/menu`. Testy: `ui_render_test` (oba backendy), wiersze `ui.` i `play.ui` w `editor_build_headless` i `editor_build_window`, `example_menu`.

## Użycie

```cpp
poligon::UserInterface ui(renderer, poligon::UiConfig{"game", "data/ui", 1080.0f});
ui.LoadFont("data/ui/fonts/MyFont.ttf", true, error);
ui.LoadTranslations("en.txt", error);
Rml::DataModelConstructor model = ui.GetContext()->CreateDataModel("game");  // wartości pokazywane i zmieniane
model.Bind("health", &health);
Rml::ElementDocument* hud = ui.LoadDocument("hud.rml", error);
hud->Show();
// co tick: ui.Update(input, actions, tick.delta_seconds);
// co klatkę, przed BeginFrame: ui.PrepareDraw(); między BeginFrame a EndFrame: ui.Draw();
```

Z `Application` wszystko to dzieje się samo: gra, której `ApplicationConfig::ui_folder` (folder `ui` projektu) istnieje, dostaje `UserInterface` (`GetUi()`), jego akcje są dodawane przed `OnSetUpInput`, co tick bierze wejście przed `OnTick`, a co klatkę jest rysowany po `OnDraw`; Escape jest wtedy „wstecz” interfejsu i nie kończy gry.

- **Rysowanie**: geometria RmlUi idzie do `Renderer::CreateGeometry2D` i `DrawGeometry2D` (w przebiegu nakładki, po tone mappingu i przed oknami debugowania, w kolejności pozostałych wywołań 2D; [rendering.md](rendering.md), 2D i tekst): kolory przemnożone przez alfę, jak daje je RmlUi, tekstury czytane takie, jakie są, wynik mieszany w liniowym świetle (półprzezroczysta biel na czerni to 188, jak przy `DrawRect`). Prostokąty obcinania i przekształcenia (elementy obrócone lub skalowane) są rysowane. Tekstury (obrazki znaków RmlUi i obrazy) można tworzyć tylko poza klatką, więc `Update` i `PrepareDraw` uruchamiają rysowanie RmlUi raz bez rysowania, żeby je zrobić; `Draw` potem tylko rysuje.
- **Rozmiar i skala**: kontekst ma rozmiar obrazu; rozmiary w `dp` skalują się z jego wysokością (1 dp to wysokość / `reference_height` pikseli, domyślnie 1080), więc menu ułożone przy 1080 pikselach wygląda tak samo przy 720 i 2160; `px` zostają pikselami. `SetPictureSize` dla render targetu innego rozmiaru.
- **Wejście**: `AddUiActions(input)` dodaje akcje, które czyta interfejs, z przypisaniami: `ui_pointer_x`, `ui_pointer_y` (gdzie jest kursor: `Input::BindMousePosition`), `ui_click` (lewy przycisk myszy), `ui_scroll` (kółko: `BindMouseWheel`), `ui_up`, `ui_down`, `ui_left`, `ui_right` (strzałki, krzyżak i lewa gałka pada), `ui_accept` (Enter, South pada), `ui_back` (Escape, East pada). `Update(input, actions, dt)` zamienia je na ruchy wskaźnika RmlUi, kliknięcia, przewijanie i przechodzenie między elementami (RCSS `nav: auto`; `tab-index: auto` i `focus: auto` robią element zdolnym do fokusu); zatwierdzenie klika to, co ma fokus (przycisk, pole do zaznaczenia), lewo i prawo przesuwają suwak, który go ma. Jako akcje są nagrywane i odtwarzane: powtórka klika te same przyciski, sprawdzają to `ui_render_test` i `example_menu`. `IsPointerOverElement` mówi grze, żeby zostawiła kliknięcie interfejsowi (element z `pointer-events: none`, HUD, je przepuszcza).
- **Czas**: animacje i przejścia idą czasem gry z `Update` (podaje go interfejs systemowy RmlUi), nigdy zegarem, więc powtórki animują się tak samo. RmlUi bierze najwyżej 0,1 s na krok.
- **Tłumaczenia**: `LoadTranslations` czyta wiersze `klucz = tekst`; każde `@klucz` w tekście dokumentu staje się swoim tekstem przy wczytaniu dokumentu (także `@hud.health {{health}}`). Zmiana języka: wczytać drugi plik i `ReloadDocuments`.
- **Wiązanie danych**: modele danych RmlUi (`data-model`, `{{wartość}}`, `data-value`, `data-class-...`, `data-event-click="nazwa(argumenty)"` z `BindEventCallback`): gra wystawia wartości i akcje, dokumenty je pokazują i zmieniają. Wartości zmieniane przez samą grę: `DirtyVariable` albo `DirtyAllVariables` na uchwycie modelu.
- **Hot reload**: własne klasy elementów gry idą przez `RegisterElement(tag, instancer)`, które interfejs zapamiętuje i przywraca przy zniszczeniu: w edytorze interfejs gry znika razem z jej sesją przed podmianą DLL, więc nic w RmlUi nie wskazuje na stary DLL (podgląd edytora trzyma RmlUi przy życiu w tym czasie). Modele danych i słuchacze zdarzeń należą do kontekstu i znikają z nim.
- **Dla agenta**: `--dump-frame` przebiegu bez okna zawiera interfejs; `DumpElements()` to każdy pokazany element jako wiersz (tag, id, klasy, `:focus`, `:checked`, jego pudełko w pikselach, tekst); `ClickElement(id)` klika element tak jak wskaźnik. W edytorze: `play.ui`, `play.ui_click id=`, a dla dokumentu projektu `ui.preview`, `ui.elements`, `ui.picture` ([editor.md](editor.md)).
- **Debugger RmlUi** (jego elementy, style i zdarzenia, nad dokumentem) linkuje tylko edytor (`ui.debugger on=1` nad podglądem), więc wydana gra nie ma ani jego, ani jego czcionki (Courier Prime, SIL Open Font License, dopuszczona dla czcionek 2026-12-02).

## Uproszczenia (nazwane)

- Z efektów RmlUi 6 nie są rysowane maski obcinania (zaokrąglone `overflow: hidden`), filtry (`filter`, `backdrop-filter`: rozmycie, cień), warstwy i shadery (gradienty jako `decorator: linear-gradient`, cienie pudełek): wymagają bufora szablonu, warstw do rysowania i własnych shaderów w przebiegu nakładki. Bez nich RmlUi rysuje resztę (je pomija); każdy byłby osobną pracą, gdy gra będzie go potrzebować.
- Tekst wpisywany w pola tekstowe nie jest akcją, więc ani się nie nagrywa, ani nie trafia do interfejsu: menu z przycisków, pól, suwaków i list.
- Dokumenty, style i czcionki są czytane z folderów (folder ui gry; w wydaniu obok programu, jak poziomy), nie z ugotowanych assetów ani z archiwum.
- Wskaźnik to miejsce myszy w oknie, czyli w obrazie, gdy mają ten sam rozmiar (jak w grze bez własnego render targetu); zmienione okno z innym rozmiarem obrazu wymagałoby przeskalowania położenia.
- Klawisze przechodzenia między elementami działają w ticku wciśnięcia; przytrzymanie nie powtarza.

## Przykład

`examples/ui/menu` (`example_menu`): HUD (zdrowie jako pasek i liczba, kurs, z wartości gry przez model danych) i menu ustawień (jakość grafiki od Low do Ultra, głośność ogólna, muzyki i efektów), otwierane Escape albo East pada i obsługiwane myszą albo padem; `--language pl` bierze polskie teksty. Ustawienia są komponentem-singletonem, więc są w zrzucie stanu. Jego sprawdzenie odtwarza bez okna `menu_walkthrough.txt` (pad: otwórz, dwa razy w prawo, wybierz High, w dół, dwa razy w lewo, w dół, raz w prawo) i musi skończyć się `quality=high master=80 music=90 effects=100 menu_open=1`; obraz to `example_menu.png`.

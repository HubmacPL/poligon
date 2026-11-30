# Projekty gier

Projekt gry to jeden plik tekstowy, `NAZWA.poligon`, który mówi, gdzie leży wszystko, co należy do gry. Edytor go otwiera, a gra czyta, więc żadne nie potrzebuje ścieżek w wierszu poleceń. `poligon new` (albo File, New project w edytorze) robi całą grę gotową do zbudowania.

Nagłówki: `poligon/scene/project.h` (plik), `poligon/editor/project_template.h` (nowe projekty, strona narzędzi). Program: `tools/project_tool` (`poligon.exe`). Testy: `tests/scene/project_test.cpp` oraz `new_project_builds`, który przy każdym checku robi projekt, buduje go i uruchamia.

**Stan (2026-11-29): zrobione**, krok E planu autora razem z plikiem projektu, przed pędzlami (krok D), których namalowane mapy będą leżeć w projekcie.

## Nowa gra

```
poligon new C:\games\hunt
cd C:\games\hunt
cmake --preset dev          (z wiersza poleceń Visual Studio 2022 x64)
cmake --build build
build\bin\hunt_editor.exe
```

```
hunt/
  hunt.poligon              plik projektu
  CMakeLists.txt, src/      gra: main.cpp, components.h/.cpp (wspólne), editor_main.cpp
  levels/  prefabs/         pliki tekstowe
  assets/assets.txt         lista assetów (źródła względem assets/)
  cooked/  land/            robi je edytor, nie do gita (są w .gitignore)
  README.md                 jak budować
  CMakeUserPresets.json     gdzie na tym komputerze jest Poligon, nie do gita
```

- Gra (`hunt.exe`) to `Application` ([scene.md](scene.md)) z postacią na W, S, A, D i spacji oraz jednym własnym komponentem (`Spinner`). Jej edytor (`hunt_editor.exe`) to edytor Poligonu z tymi samymi komponentami: komponenty gry są w C++, więc jej poziomy wczyta tylko edytor z nimi zbudowany.
- Gdzie jest Poligon: `poligon new` zapisuje miejsce, z którego działa, czyli paczkę poligon-dev albo folder buildu repozytorium (`build/dev`, a też `build/release`, jeśli jest zbudowany). Folder buildu sam jest paczką: `find_package(poligon)` znajduje `build/dev/cmake/poligonConfig.cmake`, dla jednej konfiguracji tego folderu.
- Nazwa projektu ma litery, cyfry i `_`; bierze się z nazwy folderu (co nie może w niej stać, staje się `_`). Niczego nie nadpisuje: plik projektu, który już jest, zatrzymuje wszystko, zanim cokolwiek zostanie zapisane.

## Plik projektu

```
poligon-project 1
name hunt
start_level levels/start.level
levels levels
prefabs prefabs
asset_list assets/assets.txt
asset_sources assets              # może być folderem gdzie indziej
cooked cooked
land land
game build/bin/hunt.exe
editor build/bin/hunt_editor.exe
```

Ścieżki są względem pliku (albo bezwzględne) i mogą mieć spacje; pominięty wiersz zachowuje domyślną wartość (te powyżej; game i editor: brak). Nieznane słowo albo brak wartości to błąd z numerem wiersza.

- `ApplicationConfig::project` i `EditorConfig::project` podają plik; szukany jest w folderze programu i do siedmiu folderów wyżej (`FindProject`), więc znajdzie się z `build/bin` i obok wydanej gry. `--project ŚCIEŻKA` go zastępuje. Uzupełnia tylko to, co config zostawia puste.
- Gra bierze folder cooked albo leżące obok `cooked.pak`, to, co jest.

## W edytorze

- `editor hunt.poligon` albo własny edytor gry bez argumentów. File, New project i Open project uruchamiają drugi edytor: własny edytor projektu, gdy jest zbudowany, inaczej ten sam program (wtedy poziomy z własnymi komponentami gry się nie otworzą, co powie).
- Lista assetów jest pieczona na starcie, gdy zmieni się na dysku (sprawdzane mniej więcej co sekundę) i przez File, Cook assets. Model już wczytany pokaże zmianę po ponownym uruchomieniu edytora. Pieczenie zatrzymuje okno, aż się skończy.
- Okno Files pokazuje poziomy projektu (podwójne kliknięcie otwiera), prefaby, modele, dźwięki i jego folder; nazwy poziomów podane w `level.open` i `level.save_as` bez folderu są brane z folderu poziomów i dostają `.level`. Układ okien i kopie do odzyskania są w `.poligon_editor` projektu, nie do gita.
- Ląd trafia do `land/` projektu, pod nazwą poziomu: **Add land** w oknie Land robi od razu ląd 1 x 1 km ([editor.md](editor.md)).
- Play uruchamia grę projektu z tym poziomem; mówi, gdy gra nie jest jeszcze zbudowana. Sam jej nie buduje.
- Otwarcie innego poziomu, nowego, innego projektu albo zamknięcie okna najpierw pyta, gdy coś jest niezapisane.

## Sprawdzone

- `project_test`: plik czytany, zapisany tak samo, złe odrzucane z numerem wiersza; nowy projekt się wczytuje, a jego pliki są tam, gdzie mówi, w folderze ze spacją; zła nazwa albo plik, który już jest, nie robią niczego; znaleziony dwa foldery wyżej.
- `new_project_builds` (preset dev): `poligon new`, konfiguracja i budowanie na `build/dev`, jego własny CTest przechodzi, dwa uruchomienia gry dają ten sam skrót stanu, jego edytor otwiera poziom (6 encji). 16 s.

## Uproszczenia (nazwane)

- Edytor nie buduje kodu C++ gry.
- Projekt nie pakuje jeszcze wydanej gry (wypieczone assety i ląd leżą w jego folderach).
- Build nowego projektu z AddressSanitizerem wymaga paczki poligon-dev: foldery buildu repozytorium są paczkami tylko w zwykłych presetach.

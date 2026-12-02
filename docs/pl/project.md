# Projekty gier

Projekt gry to jeden plik tekstowy, `NAZWA.poligon`, który mówi, gdzie leży wszystko, co należy do gry. Edytor go otwiera, a gra czyta, więc żadne nie potrzebuje ścieżek w wierszu poleceń. `poligon new` (albo File, New project w edytorze) robi całą grę; buduje ją edytor.

Nagłówki: `poligon/scene/project.h` (plik), `poligon/scene/game_module.h` (kod gry jako moduł), `poligon/editor/project_template.h` (nowe projekty, strona narzędzi), `poligon/editor/release.h` (wydania, strona narzędzi). Programy: `tools/project_tool` (`poligon.exe`), `tools/game_host` (`poligon_game_host.exe`). CMake: `poligon_add_game` (`cmake/PoligonGame.cmake`). Przykłady: `examples/scene/game_module`, `examples/editor/project`. Testy: `project_test`, `new_project_builds`, `project_release`, `editor_build_headless`, `editor_build_window`, `build_output_test`.

**Stan (2026-11-30): zrobione**: kod gry jako DLL, który edytor buduje, wczytuje i wymienia podczas działania, skrypty, Play, który buduje, wydania.

## Nowa gra

```
poligon new C:\games\hunt
editor C:\games\hunt\hunt.poligon
```

Edytor przy pierwszym starcie buduje kod gry (kilkanaście sekund) i otwiera jej poziom. Potrzebuje Visual Studio 2022 albo jego Build Tools, które sam znajduje.

```
hunt/
  hunt.poligon              plik projektu
  CMakeLists.txt, src/      gra: game.cpp, scripts.cpp, scripts/*, main.cpp
  levels/  prefabs/         pliki tekstowe
  ui/                       interfejs gry, gdy go ma (ui.md): dokumenty, style, czcionki, teksty
  assets/assets.txt         lista assetów (źródła względem assets/)
  cooked/  land/            robi je edytor, nie do gita (są w .gitignore)
  CLAUDE.md                 co o projekcie musi wiedzieć agent AI
  README.md                 jak budować ręcznie
  CMakeUserPresets.json     gdzie na tym komputerze jest Poligon, nie do gita
  .vscode/                  skąd VS Code zna nagłówki silnika: z build/compile_commands.json, zapisywanego przez build; do starszego projektu edytor sam dodaje te dwa pliki, a istniejących nie zmienia
```

- Gra (`hunt.exe`) to `Application` ([scene.md](scene.md)) z postacią na W, S, A, D i spacji oraz jednym skryptem (`Spinner`).
- Gdzie jest Poligon: `poligon new` zapisuje miejsce, z którego działa, czyli paczkę poligon-dev albo folder buildu repozytorium (`build/dev`, a też `build/release`, jeśli jest zbudowany). Folder buildu sam jest paczką: `find_package(poligon)` znajduje `build/dev/cmake/poligonConfig.cmake`, dla jednej konfiguracji tego folderu.
- Nazwa projektu ma litery, cyfry i `_`; bierze się z nazwy folderu (co nie może w niej stać, staje się `_`). Niczego nie nadpisuje: plik projektu, który już jest, zatrzymuje wszystko, zanim cokolwiek zostanie zapisane.

## Skrypty

Skrypt to komponent (zwykłe wartości, zapisywane w poziomach, widoczne w edytorze) i system, który w każdym ticku działa na każdej encji z tym komponentem, w `src/scripts/NAZWA.h` i `.cpp`. `script.new name=BlackBear` (Build, New script; albo „a new script...” na liście komponentów w inspektorze, co od razu daje go encji) robi skrypt z komponentem o jednej składowej i systemem, który przesuwa encję, i dopisuje jego wiersze do `src/scripts.cpp`, który woła wszystkie skrypty w tej kolejności. Kod skryptu zrobionego w oknie od razu otwiera się w edytorze tekstu; później przez „open the code” w inspektorze (`script.open`) albo podwójnym kliknięciem pliku w Files, Project. Skrypt, który wymaga innych komponentów, mówi o tym (`scene.RequireComponent`), a na inne encje wskazuje składowymi `poligon::EntityRef` ([scene.md](scene.md)). Tylko C++ (decyzja 1 planu); zasady systemów są w [ecs.md](ecs.md).

## Kod gry jako moduł

`poligon_add_game(hunt MAIN src/main.cpp SOURCES ... INCLUDE src)` buduje te same obiekty na dwa sposoby:

| | Co to jest | Do czego |
|---|---|---|
| `hunt.exe` | gra z wlinkowanym silnikiem | to, co się wydaje, i testy |
| `hunt_module.dll` | sam kod gry, na `poligon_dev.dll` | edytor i Play, podczas pracy |

- `poligon_dev.dll` to cały silnik jako jeden DLL, złożony z obiektów jego bibliotek statycznych, żeby edytor i moduł gry używały jednego silnika, jednego Dear ImGui i jednego flecs. Buduje się z repozytorium (`POLIGON_BUILD_DEV_DLL`, nie przy analizie statycznej) i jest w zoptymalizowanej części poligon-dev. Wydana gra nic z niego nie ma. Oba sposoby dają ten sam hash stanu (`example_game_module_dll`, `new_project_builds`).
- Moduł ma jedną funkcję, `PoligonGetGameModule`, która daje jego `GameModule`: jak gra jest skonfigurowana, jej komponenty i jak powstaje jej `Application`. Edytor woła tylko komponenty; systemy tworzy gra.
- `LoadedGameModule::Load` najpierw kopiuje plik (i jego `.pdb`), żeby następny build mógł go zapisać, i odmawia z podaniem powodu, gdy pliku nie ma, jest starszy niż DLL silnika albo zbudowany dla innej konfiguracji: kod Debug i zoptymalizowany się nie mieszają, więc typ buildu modułu jest taki jak edytora, który go wczytuje (Debug dla `build/dev`, zoptymalizowany dla poligon-dev i `build/release`; preset `dev` projektu tak powstaje).
- **Wymiana.** Po buildzie edytor bierze poziom jako tekst razem z historią, niszczy swoją scenę i świat, wymienia DLL i czyta tekst z powrotem (`EditorDocument::ExchangeComponents`). Składowe o tej samej nazwie zachowują wartości, jeśli nadal się czytają; wiersz, którego nowy kod nie zna (komponent albo składowa, których już nie ma, wartość innego typu), jest pomijany i nazwany w konsoli oraz w `left_out` z `build.run`; komponent zostaje, z wartością domyślną tej składowej. Kroki zrobione starszym kodem nadal można cofać, z takim samym pomijaniem. Dwadzieścia wymian z rzędu jest częścią testu. Pierwsze wczytanie w projekcie przebiega tak samo.
- Czego wymiana nie zachowuje: zmiennych statycznych w kodzie gry (stan trzymaj w komponentach). Sam silnik nie jest wymieniany: po jego zmianie edytor uruchamia się ponownie.
- Awaria w module jest raportowana z funkcją, plikiem i wierszem jak każda inna ([crashes.md](crashes.md)).
- `poligon_game_host GRA_module.dll [opcje]` uruchamia moduł w osobnym programie, z wierszem poleceń gry.

## Plik projektu

```
poligon-project 1
name hunt
start_level levels/start.level
levels levels
prefabs prefabs
materials materials
shaders shaders
asset_list assets/assets.txt
asset_sources assets              # może być folderem gdzie indziej
cooked cooked
land land
game build/bin/hunt.exe
module build/bin/hunt_module.dll
build build
title The Hunt                    # to, co czytają gracze; bez tego nazwa
version 1.0.0                     # od jednej do czterech liczb
company Example
icon icon.ico
release_files release_files       # trafia do wydania bez zmian (autorzy, własny README.txt)
```

Ścieżki są względem pliku (albo bezwzględne) i mogą mieć spacje; pominięty wiersz zachowuje domyślną wartość (te powyżej; game, editor i module: brak). Nieznane słowo albo brak wartości to błąd z numerem wiersza. Nazwa pliku `module` bez końcówki to cel CMake. Projekty sprzed 2026-11-30 mają zamiast tego `editor build/bin/hunt_editor.exe`: własny edytor z wlinkowanymi komponentami, który nadal działa; ich kodu edytor nie buduje ani nie wymienia.

- `ApplicationConfig::project` i `EditorConfig::project` podają plik; szukany jest w folderze programu i do siedmiu folderów wyżej (`FindProject`), więc znajdzie się z `build/bin` i obok wydanej gry. `--project ŚCIEŻKA` go zastępuje. Uzupełnia tylko to, co config zostawia puste.
- Gra bierze folder cooked albo leżące obok `cooked.pak`, to, co jest.

## Wydanie

```
poligon release hunt.poligon [--folder FOLDER] [--preset NAZWA] [--ticks N] [--no-test] [--zip] [--json]
```

albo `release.build` w edytorze (Build, Make a release; okno Release), które uruchamia ten program w tle i wymaga zapisanego poziomu. Do `release/hunt-1.0.0-windows-x64`:

1. budowane są shadery, które się zmieniły, pieczona jest lista assetów;
2. program gry jest budowany we własnym folderze (`build/release_PRESET`) presetem CMake `release`, a gdy go nie ma, `dev` (z paczką poligon-dev `dev` jest już zoptymalizowany);
3. każdy poziom jest rozgrywany bez okna tam, gdzie program powstał (120 ticków); przy tym powstaje ląd, którego brakuje albo który jest nieaktualny;
4. składanie: program i DLL-e, które wymienia, `cooked.pak` (to, co wymieniają lista assetów i folder shaderów, nic więcej), poziomy, prefaby i materiały jako jawny tekst (decyzja autora z 2026-11-30), folder `ui` taki, jaki jest, przypisania klawiszy, pliki, które poziomy wymieniają obok siebie, upieczone lądy poziomów, `licenses/`, `README.txt`, plik projektu z wierszami potrzebnymi grze i `release_files`;
5. każdy poziom jest rozgrywany w wydaniu. Inny hash stanu niż w kroku 3, skarga gry, której wcześniej nie było, albo plik, który wydanie samo zrobiło (ląd, który musiało upiec), to błąd.

Dopiero wtedy zastępowane jest poprzednie wydanie: nieudane zostawia je, jakie było, także gdy ktoś właśnie w nie gra. Folder, który istnieje i nie jest wydaniem tej gry, jest odrzucany. `NAZWA-WERSJA-windows-x64.pdb` obok służy do czytania raportów z awarii. `--json` wypisuje wiersz `RELEASE {...}` ze wszystkim (w `release.status` jest to `report`); błędy kompilatorów mają plik i wiersz, jak w buildzie.

- **Wersja, tytuł, firma, ikona** to to, co Windows pokazuje o programie: `poligon_add_game` zapisuje je w pliku zasobów z pliku projektu. Ustawia się je przez `project.set`, w oknie Release albo ręcznie. `project.icon picture=PLIK` robi `icon.ico` (256, 64, 48, 32, 16 pikseli) z obrazka (taki, który nie jest kwadratem, trafia na środek przezroczystego kwadratu). Tytuł jest też tytułem okna.
- Wydany program nie otwiera konsoli. To, dlaczego nie startuje (poziom, który się nie czyta), mówi wtedy w okienku, nigdy w uruchomieniu bez okna ani gdy ktoś czyta jego wyjście.
- Projekt, którego jedynym Poligonem jest `build/dev`, dostaje wydanie Debug, z ostrzeżeniem: taki program jest wolny i działa tylko tam, gdzie jest Visual Studio. Najpierw `cmake --build --preset release` w repozytorium, i tak samo po każdej zmianie silnika (nagłówki są czytane z repozytorium, więc starszy `build/release` do nich nie pasuje).
- W wydaniu nie ma Microsoft Visual C++ Redistributable; `README.txt` mówi, skąd go wziąć.

## W edytorze

- **Build** (Ctrl+B, `build.run`) buduje w tle; okno działa dalej. Nieudany build niczego nie zmienia: zostaje stary kod. Błędy i ostrzeżenia kompilatora, linkera, CMake i kompilatora shaderów są danymi (`file`, `line`, `column`, `code`, `text`) w odpowiedzi `build.run` i w `build.status`, a w oknie Problems listą, w której kliknięcie otwiera plik na wierszu (`files.open`: VS Code z folderem projektu, gdy jest na PATH, albo polecenie ze zmiennej `POLIGON_CODE_EDITOR` z `{file}` i `{line}`, inaczej Notatnik). Z innego programu `build.run` odpowiada po zakończeniu buildu (`wait=0`: od razu). `build.stop` go zatrzymuje, `build.output` to wszystko, co wypisał.
- **Play** (F5, `play.run`) najpierw buduje, potem uruchamia moduł w osobnym programie (`poligon_game_host`) z poziomem takim, jaki jest w edytorze.
- File, New project i Open project uruchamiają drugi edytor.
- Lista assetów jest pieczona na starcie, gdy zmieni się na dysku (sprawdzane mniej więcej co sekundę) i przez File, Cook assets. Model już wczytany pokaże zmianę po ponownym uruchomieniu edytora. Pieczenie zatrzymuje okno, aż się skończy.
- Okno Files pokazuje poziomy projektu (podwójne kliknięcie otwiera), prefaby, modele, dźwięki i jego folder; nazwy poziomów podane w `level.open` i `level.save_as` bez folderu są brane z folderu poziomów i dostają `.level`. Układ okien, kopie do odzyskania i kopie modułu są w `.poligon_editor` projektu, nie do gita.
- Ląd trafia do `land/` projektu, pod nazwą poziomu: **Add land** w oknie Land robi od razu ląd 1 x 1 km ([editor.md](editor.md)).
- Otwarcie innego poziomu, nowego, innego projektu albo zamknięcie okna najpierw pyta, gdy coś jest niezapisane.

## Sprawdzone

- `project_test`: plik czytany, zapisany tak samo, złe odrzucane z numerem wiersza; nowy projekt się wczytuje, a jego pliki są tam, gdzie mówi, w folderze ze spacją; zła nazwa albo plik, który już jest, nie robią niczego; znaleziony dwa foldery wyżej.
- `new_project_builds` (preset dev): `poligon new`, konfiguracja i budowanie na `build/dev`, jego własny CTest przechodzi, dwa uruchomienia gry i jedno jej modułu dają ten sam hash stanu, edytor otwiera poziom (6 encji). 14 s.
- `editor_build_headless`, `editor_build_window` (preset dev, 36 i 26 s, tyle trwa 30 i 13 buildów): samymi poleceniami kod zbudowany przy starcie edytora, skrypt zrobiony i dany encji, składowa dodana z zachowaniem wartości pozostałych, kod, który się nie kompiluje, nie linkuje, i plik CMake nie do odczytania (z plikiem, wierszem i kodem; nic się nie zmienia), plik otwarty na wierszu, składowa o zmienionym typie z wartością pominiętą i nazwaną, cofanie przez wymianę, zatrzymany build, dwadzieścia wymian z rzędu (trzy z oknem), Play z poziomem takim, jaki jest, żadnej kopii na koniec.
- `project_release` (preset dev, około 55 s): poleceniami edytora tytuł, wersja, ikona, shader, potem wydanie z poziomem z lądem; co w nim jest i czego nie ma; wersja i ikona czytane przez Windows; gra z archiwum w innym miejscu, bez projektu, do tego samego stanu; jeszcze raz z wiersza poleceń; błędy kompilatora, kompilatora shaderów, assetów i poziomu, po których poprzednie wydanie nadal jest; folder niebędący wydaniem i wydanie, w które ktoś gra, zostają nietknięte.
- `build_output_test`: to, co wypisują narzędzia, odczytane jako dane.

## Uproszczenia (nazwane)

- Wydanie rozgrywa poziomy bez okna i bez sterowania: dowodzi, że wszystko jest na miejscu i że stan jest ten sam, a nie że obraz jest ten sam.
- Nie ma instalatora ani podpisu programu. Gracze mogą czytać i zmieniać poziomy i prefaby.
- Wydawane są całe foldery `levels`, `prefabs` i `materials`, także to, czego nie używa żaden poziom.
- Build nowego projektu z AddressSanitizerem wymaga paczki poligon-dev i nie ma modułu: edytor paczki to build zoptymalizowany.
- Wartość składowej, która po zmianie nazywa się inaczej, jest pomijana; zmiana nazwy nie jest śledzona.
- Play nie czeka na wcześniejszą grę: za każdym razem uruchamia kolejny program.
- `build.run wait=1` w skrypcie poleceń (`commands.run_script`) zatrzymuje okno do końca buildu.

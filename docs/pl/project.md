# Projekty gier

Projekt gry to jeden plik tekstowy, `NAZWA.poligon`, który mówi, gdzie leży wszystko, co należy do gry. Edytor go otwiera, a gra czyta, więc żadne nie potrzebuje ścieżek w wierszu poleceń. `poligon new` (albo File, New project w edytorze) robi całą grę; buduje ją edytor.

Nagłówki: `poligon/scene/project.h` (plik), `poligon/scene/game_module.h` (kod gry jako moduł), `poligon/editor/project_template.h` (nowe projekty, strona narzędzi), `poligon/editor/release.h` (wydania, strona narzędzi), `poligon/editor/engine_versions.h` i `poligon/editor/upgrade.h` (wersje silnika, strona narzędzi). Programy: `tools/project_tool` (`poligon.exe`), `tools/game_host` (`poligon_game_host.exe`). CMake: `poligon_add_game`, `poligon_add_game_tests` (`cmake/PoligonGame.cmake`). Przykłady: `examples/scene/game_module`, `examples/editor/project`. Testy: `project_test`, `new_project_builds`, `project_release`, `editor_build_headless`, `editor_build_window`, `build_output_test`, `engine_upgrade`.

**Stan (2026-12-02): zrobione**: kod gry jako DLL, który edytor buduje, wczytuje i wymienia podczas działania, skrypty, Play, który buduje, wydania, wersje silnika obok siebie i przenoszenie gry między nimi, własne testy gry.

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
  tests/recordings/         wejście, które odtwarzają testy gry; tests/expected/: stany, do których dochodzą (niżej)
  cooked/  land/            robi je edytor, nie do gita (są w .gitignore)
  CLAUDE.md                 co o projekcie musi wiedzieć agent AI
  README.md                 jak budować ręcznie
  CMakeUserPresets.json     gdzie na tym komputerze jest Poligon, nie do gita
  .vscode/                  skąd VS Code zna nagłówki silnika: z build/compile_commands.json, zapisywanego przez build; do starszego projektu edytor sam dodaje te dwa pliki, a istniejących nie zmienia
```

- Gra (`hunt.exe`) to `Application` ([scene.md](scene.md)) z postacią na W, S, A, D i spacji oraz jednym skryptem (`Spinner`).
- Gdzie jest Poligon: plik projektu podaje wersję silnika (`engine 0.2.0`), a `poligon new` wpisuje wersję folderu, z którego działa: zainstalowanej wersji albo folderu buildu repozytorium (`build/dev`), który wtedy podaje też `engine_folder` (Wersje silnika, niżej). Z tego powstaje `CMakeUserPresets.json`. Folder buildu sam jest paczką: `find_package(poligon)` znajduje `build/dev/cmake/poligonConfig.cmake`, dla jednej konfiguracji tego folderu.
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
engine 0.2.0                      # wersja Poligonu, na której stoi gra
engine_folder ../poligon/build/dev  # na jakiś czas w jej miejsce (Wersje silnika)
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
3. lądy poziomów są wypiekane do folderu `land` projektu, gdy ich brak albo są nieaktualne (przez narzędzie: gra tylko czyta swój ląd), potem każdy poziom jest rozgrywany bez okna tam, gdzie program powstał (120 ticków);
4. składanie: program i DLL-e, które wymienia, `cooked.pak` (to, co wymieniają lista assetów i folder shaderów, nic więcej), poziomy, prefaby i materiały jako jawny tekst (decyzja autora z 2026-11-30), folder `ui` taki, jaki jest, przypisania klawiszy, pliki, które poziomy wymieniają obok siebie, upieczone lądy poziomów, `licenses/`, `README.txt`, plik projektu z wierszami potrzebnymi grze i `release_files`;
5. każdy poziom jest rozgrywany w wydaniu. Inny hash stanu niż w kroku 3, skarga gry, której wcześniej nie było, albo plik, który wydanie samo zrobiło (ląd, który musiało upiec), to błąd.

Dopiero wtedy zastępowane jest poprzednie wydanie: nieudane zostawia je, jakie było, także gdy ktoś właśnie w nie gra. Folder, który istnieje i nie jest wydaniem tej gry, jest odrzucany. `NAZWA-WERSJA-windows-x64.pdb` obok służy do czytania raportów z awarii. `--json` wypisuje wiersz `RELEASE {...}` ze wszystkim (w `release.status` jest to `report`); błędy kompilatorów mają plik i wiersz, jak w buildzie.

- **Wersja, tytuł, firma, ikona** to to, co Windows pokazuje o programie: `poligon_add_game` zapisuje je w pliku zasobów z pliku projektu. Ustawia się je przez `project.set`, w oknie Release albo ręcznie. `project.icon picture=PLIK` robi `icon.ico` (256, 64, 48, 32, 16 pikseli) z obrazka (taki, który nie jest kwadratem, trafia na środek przezroczystego kwadratu). Tytuł jest też tytułem okna.
- Wydany program nie otwiera konsoli. To, dlaczego nie startuje (poziom, który się nie czyta), mówi wtedy w okienku, nigdy w uruchomieniu bez okna ani gdy ktoś czyta jego wyjście.
- Projekt, którego jedynym Poligonem jest `build/dev`, dostaje wydanie Debug, z ostrzeżeniem: taki program jest wolny i działa tylko tam, gdzie jest Visual Studio. Najpierw `cmake --build --preset release` w repozytorium, i tak samo po każdej zmianie silnika (nagłówki są czytane z repozytorium, więc starszy `build/release` do nich nie pasuje).
- W wydaniu nie ma Microsoft Visual C++ Redistributable; `README.txt` mówi, skąd go wziąć.

## Wersje silnika

Gra powstaje w innym repozytorium i żyje długo, a silnik zmienia się pod nią: dlatego gra stoi na znanej wersji silnika i przechodzi na nową świadomie, w sposób sprawdzalny (plan autora z 2026-12-02).

**Wersja** jest w jednym miejscu: `project(poligon VERSION 0.2.0)` w `CMakeLists.txt` Poligonu. Ma ją kod (`GetEngineVersion`, `poligon/core/version.h`), folder buildu i paczka trzymają ją w `poligon-version.txt`, paczka także w nazwie folderu (`poligon-dev-0.2.0-windows-x64`), a `poligon --version` i `editor --version` wypisują ją razem z folderem, w którym leżą. 0.2.0 (2026-12-02) to pierwsza wersja, którą się instaluje; 0.1.0 było wydaniem z 2026-10-26.

**Wersje obok siebie.** Zainstalowana wersja to folder: `C:\Poligon\0.2.0`, rozpakowana paczka poligon-dev (zmienna `POLIGON_ENGINES` przenosi je gdzie indziej; testy tak robią). `tools\package_dev.ps1 -Install` kładzie tam zrobioną paczkę, `tools\poligon.exe install` rozpakowanej paczki robi to samo. Folder, który już jest, nigdy nie jest nadpisywany: zainstalowaną wersję usuwa się ręcznie. Bez instalatora, launchera i aktualizacji przez sieć: wersje to foldery.

```
poligon engines [--json]               zainstalowane wersje
poligon engine [PROJEKT] [--json]      co podaje projekt i na jakim folderze się buduje
```

**Projekt podaje swoją wersję** wierszem `engine 0.2.0`. Wpisuje go `poligon new`. `CMakeUserPresets.json` zostaje i powstaje z tego wiersza (przez `poligon new`, `upgrade`, `engine-folder` i przez edytor przy starcie, gdy się różni), a folder buildu skonfigurowany na innym Poligonie przy następnym buildzie konfiguruje się od nowa. Dlaczego presety zostają, a wiersz ich nie zastępuje: CMake, VS Code i build edytora czytają je takie, jakie są, gra budowana ręcznie nie potrzebuje niczego więcej, a plik projektu nie trzyma ścieżek tego komputera (wersję, nie `C:\Poligon`), które trzymają presety, nie do gita.

**Edytor innej wersji** niż projektu uruchamia właściwy z tym samym wierszem poleceń i oddaje jego kod wyjścia (`editor: this editor is Poligon 0.3.0 (...); hunt is on Poligon 0.2.0: starting C:\Poligon\0.2.0\tools\editor.exe`). Nie odmawia, bo projekt na zainstalowanej wersji nigdy nie jest przeznaczony dla innego edytora, a uruchomienie właściwego to to, co autor zrobiłby ręcznie. Gdy tej wersji nie ma, odmawia, z kodem wyjścia 2 i okienkiem, gdy ma okno, mówiąc, jakie wersje są i co zrobić: zainstalować ją albo `poligon upgrade` na wersję edytora. Projekt bez wiersza `engine` otwiera się w każdym edytorze, jak dotąd.

**Build repozytorium zamiast wersji**, na czas pracy nad luką silnika razem z grą:

```
poligon engine-folder ..\poligon\build\dev [PROJEKT]     gra buduje się na tym folderze
poligon engine-folder off [PROJEKT]                     z powrotem na swojej wersji
```

Wiersz `engine_folder` trafia do pliku projektu, względnie do niego, gdy się da, więc commit gry mówi, że potrzebuje silnika, który nie jest wydany; `engine` zostaje, jak był. Otwiera go edytor tego folderu buildu (`build\dev\bin\editor.exe`).

**Przejście na inną wersję:**

```
poligon upgrade 0.3.0 [PROJEKT] [--no-test] [--json]
```

albo `engine.upgrade version=0.3.0` w edytorze (stan: `engine.status`; `engine.version` mówi, jaka jest wersja edytora, projektu i zainstalowane). Robi to `poligon.exe` wersji docelowej (inny go uruchamia): używany jest jej cooker i jej kompilator shaderów.

1. Plik projektu dostaje `engine 0.3.0` (`engine_folder` znika), `CMakeUserPresets.json` powstaje dla tego folderu, a foldery buildu gry, które znalazły innego Poligona, konfigurują się od nowa.
2. Shadery gry budują się od nowa; assety są przecookowane, gdy nowy cooker cookuje inaczej (jego wersja jest w tym, co sprawdza).
3. Gra jest konfigurowana i budowana; błędy kompilatora, linkera i CMake są danymi z plikiem i wierszem.
4. Idą testy gry (`ctest`, niżej).

`--json` wypisuje wiersz `UPGRADE {...}`: `ok`, `switched`, `from`, `to`, `built`, `errors` (plik, wiersz, kolumna, kod, tekst), `tests` (każdy z `passed`, `hash_before` jak zapisany, `hash_after`, `hash_changed`), `failed_tests` i `to_do`, po wierszu na każdą rzecz do poprawy. Kod wyjścia 0: na nowej wersji i wszystko w porządku; 1: na nowej wersji z czymś do poprawy; 2: odmowa, nic się nie zmieniło (wersji nie ma, projekt się nie czyta).

Nieudany upgrade zostawia projekt na nowej wersji, w całości: plik projektu, presety i folder buildu są dla niej, z listą tego, co poprawić. Dlaczego nie z powrotem na starej: błędy są błędami nowej wersji i poprawia się je na jej nagłówkach (decyzja autora: agent poprawia grę jednym promptem na podstawie błędów kompilatora i testów), starej wersji może już nie być, a powrót to ta sama komenda ze starą wersją. Test, którego stan zmienił się celowo, utrwala `cmake --build build --target NAZWA_update_expected` i commit. Bez starzenia API i bez notatek upgrade'u (decyzje autora z 2026-12-02): co się zmieniło między wersjami, mówi git log silnika.

## Testy gry

`poligon new` robi grę z testami w CTest (`poligon_add_game_tests(NAZWA)` w jej `CMakeLists.txt`):

| Test | Co robi |
|---|---|
| `NAZWA_level_POZIOM` | każdy `levels/*.level` rozegrany bez okna przez 120 ticków |
| `NAZWA_replay_PLIK` | każdy `tests/recordings/*.txt` (wejście jako tekst, [input.md](input.md)) odtworzony na poziomie startowym, tyle, ile trwa; szablon ma `walk.txt`, marsz do przodu i skok |

Każdy porównuje hash stanu, do którego dochodzi, z `tests/expected/TEST.TYP_BUILDU.hash` (buildy Debug i zoptymalizowany flecs robią inne numery encji, [determinism.md](determinism.md)). Test bez zapisanej wartości zapisuje ją i przechodzi: nowa gra nie ma się z czym porównać, więc pierwsze uruchomienie jest wzorcem, a `tests/expected` należy do gita. Gdy zmiana stanu jest celowa: `cmake --build build --target NAZWA_update_expected` rozgrywa wszystkie i zapisuje, do czego dochodzą. Każdy test zapisuje też, do czego doszedł, w `build/poligon_tests/TEST.txt`, co czyta `upgrade`. `poligon_add_game_tests(NAZWA [TICKS n] [PROJECT plik] [EXPECTED folder])` w pozostałych przypadkach bierze wartości domyślne; starsze projekty bez tego wywołania mają ten jeden test, który miały.

## W edytorze

- **Build** (Ctrl+B, `build.run`) buduje w tle; okno działa dalej. Nieudany build niczego nie zmienia: zostaje stary kod. Błędy i ostrzeżenia kompilatora, linkera, CMake i kompilatora shaderów są danymi (`file`, `line`, `column`, `code`, `text`) w odpowiedzi `build.run` i w `build.status`, a w oknie Problems listą, w której kliknięcie otwiera plik na wierszu (`files.open`: VS Code z folderem projektu, gdy jest na PATH, albo polecenie ze zmiennej `POLIGON_CODE_EDITOR` z `{file}` i `{line}`, inaczej Notatnik). Z innego programu `build.run` odpowiada po zakończeniu buildu (`wait=0`: od razu). `build.stop` go zatrzymuje, `build.output` to wszystko, co wypisał.
- **Play** (F5, `play.run`) najpierw buduje, potem uruchamia moduł w osobnym programie (`poligon_game_host`) z poziomem takim, jaki jest w edytorze.
- File, New project i Open project uruchamiają drugi edytor.
- Edytor sprawdza wersję projektu przy starcie (Wersje silnika). `engine.version`, `engine.upgrade` i `engine.status` to polecenia wersji; gdy `engine.upgrade` przeniósł projekt na inną wersję, ten edytor nie buduje już jego kodu: projekt otwiera się ponownie, edytorem tamtej wersji.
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
- `engine_upgrade` (preset dev, około 45 s): dwie wersje zrobione z folderu buildu we własnym folderze zainstalowanych wersji, nowsza z nagłówkiem, który zmienia nazwę funkcji używanej przez grę i każe jej zwracać inną liczbę. Projekt zrobiony na starszej ją podaje; przeniesiony na nowszą się nie buduje (`spinner.cpp` i jego wiersz w raporcie) i zostaje na niej w całości; z powrotem tą samą komendą, ze stanem, jaki miał; edytor nowszej uruchamia edytor starszej, a gdy starszej nie ma, odmawia; `engine-folder` i z powrotem; na nowszej, poprawiony, buduje się, a oba testy padają z hashami przed i po; po `_update_expected` wszystko w porządku; `engine.version` i `engine.upgrade` w edytorze; zainstalowana wersja nienadpisana, inna zainstalowana obok, folder buildu nieinstalowany; projekt bez wiersza `engine` jak dotąd.

## Uproszczenia (nazwane)

- Wydanie rozgrywa poziomy bez okna i bez sterowania: dowodzi, że wszystko jest na miejscu i że stan jest ten sam, a nie że obraz jest ten sam.
- Nie ma instalatora ani podpisu programu. Gracze mogą czytać i zmieniać poziomy i prefaby.
- Wydawane są całe foldery `levels`, `prefabs` i `materials`, także to, czego nie używa żaden poziom.
- Build nowego projektu z AddressSanitizerem wymaga paczki poligon-dev i nie ma modułu: edytor paczki to build zoptymalizowany.
- Wartość składowej, która po zmianie nazywa się inaczej, jest pomijana; zmiana nazwy nie jest śledzona.
- Play nie czeka na wcześniejszą grę: za każdym razem uruchamia kolejny program.
- `build.run wait=1` w skrypcie poleceń (`commands.run_script`) zatrzymuje okno do końca buildu.
- `engine_upgrade` robi swoje dwie wersje z jednego folderu buildu: te same programy i biblioteki z nagłówkiem każdej wersji. Dwie paczki naprawdę zbudowane przez `package_dev.ps1` (po kilka buildów silnika każda) nie są częścią checku; jedną zainstalowaną naprawdę sprawdza się ręcznie.
- Upgrade mierzy stan sprzed zmiany tym, co trzyma `tests/expected`, a nie budując najpierw grę na starej wersji: starej wersji może już nie być, a zapisane wartości to stan, do którego gra doszła, gdy jej testy ostatnio przeszły. Stan zmieniony bez zapisania wartości pokazuje się jako zmiana upgrade'u.
- Upgrade nie sprawdza, czy edytor ma projekt otwarty; najpierw się go zamyka.
- `engine_folder` wpisany przez `poligon new` z folderu buildu to ścieżka bezwzględna.

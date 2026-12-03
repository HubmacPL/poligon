# Budowanie i sprawdzanie

## Jedno polecenie

```
powershell -ExecutionPolicy Bypass -File tools\check.ps1
```

Konfiguruje, buduje i testuje wszystkie konfiguracje, a na końcu wypisuje czas każdego kroku. Kod wyjścia 0 i ostatnia linia `CHECK PASSED` oznaczają sukces. Przy pierwszym błędzie skrypt wypisuje czasy, kończy się kodem 1 i linią `FAILED: <krok>`. To ten check musi przejść przed każdym commitem.

Jedna konfiguracja: `tools\check.ps1 -Presets dev`.

## Szybki check w trakcie pracy

```
powershell -ExecutionPolicy Bypass -File tools\check.ps1 -Quick
```

Tylko konfiguracja dev: sprawdzenie warstw, konfiguracja, budowanie i testy tego, czego może dotknąć `git diff` względem `HEAD` (oraz nowe pliki). Bez `asan` i `analyze`. Kończy się linią `CHECK QUICK PASSED` i przypomnieniem o pełnym checku, nigdy linią `CHECK PASSED`.

| Zmiana | Uruchamiane testy |
|---|---|
| `engine/src/<obszar>/` | ten obszar, obszary, które mogą go używać (tabela w Układzie silnika), i gra-zabawka: `render` uruchamia też `assets`, `world`, `debug`, `game`; `core` uruchamia wszystko |
| shader w `engine/src/render/shaders/<grupa>/` | jak `render` |
| `engine/include/`, `engine/src/render/shaders/common/` | wszystkie testy dev |
| `tests/<obszar>/`, `examples/<obszar>/` | ten obszar |
| `game/` | `game` |
| `docs/`, `*.md` | żadne |
| cokolwiek innego (`cmake/`, `tools/`, `tests/test_support.h`, presety...) | wszystkie testy dev |

Ręcznie: `-Area render,physics` uruchamia to, co zmiana w tych obszarach (`-Area all` wszystkie testy dev; obszary to `core`, `ecs`, `render`, `animation`, `physics`, `audio`, `assets`, `world`, `debug`, `scene`, `editor`, `game`), `-Filter sky_` testy o pasujących nazwach (`ctest -R`). Tabela obszarów jest w `tools/engine_areas.ps1`, z którego korzysta też `check_layers.ps1`. Testy niosą swój obszar jako etykietę CTest: `ctest --preset dev -L render`. Test zrobiony przez `poligon_add_render_test` niesie też `render`, gdziekolwiek leży.

## Testy równolegle

Presety testów `dev` i `asan` uruchamiają po 6 testów naraz i przerywają test po 900 s (`"execution": { "jobs": 6, "timeout": 900 }` w `CMakePresets.json`; zawieszony test jest błędem, a nie checkiem bez końca: `model_loading_test_d3d12` pod ASan raz zawisł na 12 godzin, przyczyna nieznana). Pomiar na komputerze z GTX 980 (6 rdzeni, 12 procesorów logicznych, 16 GB), z pulpitem na tej samej karcie, który zajmuje z niej około 1 GB:

| Zadania | dev | asan | Szczyt karty |
|---|---|---|---|
| 1 | 454 s | 743 s | |
| 4 | 99 s | 182 s | 2,2 GB |
| 6 | 84 s | 149 s | 2,3 GB |
| 8 | 77 s | nie mierzono | 2,2 GB |

Ogranicza pamięć karty, nie procesor. Gdy 4 GB się zapełnią, Windows przerzuca pamięć karty tam i z powrotem, test trwający 3 s zajmuje 200 s, a przy 12 zadaniach komputer przestał odpowiadać i trzeba go było zresetować. Test zajmuje 130 do 350 MB karty, więc 6 naraz zostawia zapas dla pulpitu. Nie podnoś tej liczby bez patrzenia na `nvidia-smi` w trakcie przebiegu.

Co sprawia, że testy sobie nie przeszkadzają:

- `frame_memory_test_*`: `RUN_SERIAL`. Jedno uruchomienie zajmuje 1,1 GB karty.
- Pliki: każdy test pisze własne. Test renderujący ma backend w nazwach plików, bo oba jego uruchomienia mogą pracować naraz (`sky_brightness_<nazwa>_d3d12.png`, folder `assets_test_vulkan`).
- Sekwencje czytające pliki innego testu są związane przez `FIXTURES_SETUP` i `FIXTURES_REQUIRED`: powtórki i klatki gry-zabawki, `model_test` i `model_viewer_draws_*`, `far_from_origin_*`. CTest uruchamia wtedy przygotowanie także, gdy filtr wybierze tylko czytającego.
- Czas: żaden test nie ma górnej granicy czasu (`game_loop_test` sprawdza tylko, że czas rzeczywisty nie biegnie szybciej od zegara), a `frame_memory_test` mierzy własny proces.

Nowy test, który nie może nakładać się z innym: wspólny plik lub folder dostaje `RESOURCE_LOCK <nazwa>` na wszystkich testach, które go używają, test potrzebujący całego zasobu komputera (większości karty, dokładnego pomiaru) `RUN_SERIAL`, a test czytający to, co napisał inny, `FIXTURES_REQUIRED`. Testu, który czasem zawodzi, nie naprawiaj powtarzaniem ani poszerzaniem progu: znajdź, co współdzieli.

## Tanie testy

- Patrz na czas nowego testu (`Test time` w wyjściu ctest). Ponad około 5 s w budowie Debug wymaga powodu.
- Używaj jednego `Renderer`, gdy test nie potrzebuje świeżego: utworzenie kosztuje 0,2 s w Debug.
- To, co powstaje raz na proces, kosztuje swoje sekundy tylko raz: szum chmur (3,7 s w Debug) i każdy zestaw tablic atmosfery (3,7 s), więc każde nowe ustawienie powietrza w teście warto policzyć.
- Obrazy tak małe, jak pozwala sprawdzenie: 256 x 256 wystarcza prawie każdemu testowi pikseli i trzyma test poniżej 350 MB karty.
- Zanim coś skrócisz, znajdź, gdzie idzie czas: zmierz, nie zgaduj.

## Konfiguracje (CMakePresets.json)

| Preset | Co to jest | Testy |
|---|---|---|
| `dev` | Debug, do codziennej pracy | tak |
| `asan` | RelWithDebInfo z AddressSanitizer | tak, plus kanarek |
| `analyze` | Debug z analizą statyczną MSVC (`/analyze`) | nie, sama kompilacja |
| `release` | RelWithDebInfo, bez dodatków | nie; poza `check.ps1` |
| `package-debug`, `package-release`, `package-asan` | to, co buduje `tools\package_dev.ps1`: biblioteki silnika z informacją debugowania w środku, a w `package-release` narzędzia | nie; poza `check.ps1` |

`release` służy do pomiaru szybkości i do oglądania ciężkich scen: `cmake --preset release`, potem `cmake --build --preset release`. Budowa Debug rysuje scenę leśną około trzy razy wolniej i ładuje ją cztery razy wolniej.

Wyniki trafiają do `build/<preset>/`; wszystkie programy i DLL do `build/<preset>/bin/`, pliki wytworzone przez testy (zrzuty klatek) do `build/<preset>/test_output/`.

## Zasady wspólne

- Każdy nasz cel (silnik, gra, przykłady, testy) linkuje `poligon_build_options`: `/W4 /WX /permissive- /utf-8`. Ostrzeżenie zatrzymuje budowę. Zależności zewnętrzne tego celu nie linkują.
- AddressSanitizer jest włączany globalnie dla wszystkiego, co buduje nasz CMake. Biblioteki z vcpkg są budowane osobno i nie są nim instrumentowane. Biblioteka uruchomieniowa sanitizera jest kopiowana obok programów.
- Test `asan_canary_detects_overflow` celowo pisze poza bufor i przechodzi tylko wtedy, gdy sanitizer to zgłosi. Jeśli zacznie padać, budowa `asan` przestała chronić.

## Opcje budowy

| Opcja | Buduje |
|---|---|
| `POLIGON_BUILD_TESTS` | `tests/` (i rejestruje je w CTest) |
| `POLIGON_BUILD_EXAMPLES` | `examples/` (każdy jest też testem CTest) |
| `POLIGON_BUILD_TOOLS` | `model_viewer`, `forest_scene`, `asset_cooker`, `terrain_tool`, `impostor_baker`, `image_tool`, `editor`, `poligon` (`project_tool`), `game_host` |
| `POLIGON_BUILD_TOY` | grę-zabawkę i jej sprawdzenia |

Wszystkie cztery są włączone, gdy Poligon jest budowanym projektem (`PROJECT_IS_TOP_LEVEL`), i wyłączone, gdy gra dodaje repozytorium przez `add_subdirectory`: wtedy budują się tylko biblioteki silnika i nic z Poligonu nie trafia do CTest gry. `image_compare` i `state_compare` budują się zawsze, gdy budują się testy, narzędzia albo zabawka. Silnik znajduje własny folder `cmake/` z `engine/CMakeLists.txt` (`POLIGON_CMAKE_DIR`), więc nie zależy od tego, który projekt jest główny.

## Środowisko

`tools\dev_env.ps1` znajduje Visual Studio 2022 (lub Build Tools) przez `vswhere` i ładuje środowisko x64 do bieżącego procesu. Stąd biorą się `cl`, `cmake` i `ninja`; nic nie jest dopisywane do systemowego PATH. Do ręcznej pracy w terminalu: `. tools\dev_env.ps1`, potem zwykłe `cmake --preset dev` itd.

## Zależności (vcpkg)

- Używamy kopii vcpkg dołączonej do Visual Studio; `dev_env.ps1` ustawia na nią `VCPKG_ROOT` na czas procesu.
- Lista zależności jest w `vcpkg.json`. Pole `builtin-baseline` przypina katalog pakietów do jednego commita, więc wersje są powtarzalne.
- Zainstalowane biblioteki trafiają do `vcpkg_installed/` w projekcie (wspólne dla wszystkich presetów). Pobrane źródła i zbudowane paczki vcpkg trzyma w swojej pamięci podręcznej w profilu użytkownika.
- Przed dodaniem zależności: poszukać gotowej biblioteki (zasada „najpierw biblioteka"), sprawdzić licencję w źródle i uzyskać zgodę autora.
- `imgui` 1.92.9 z cechami `docking-experimental`, `sdl3-binding` i `sdlgpu3-binding` (MIT; nie ciągnie nic poza SDL3): okna narzędzi i edytora. Gałąź z dokowaniem (tag `v1.92.9b-docking`, to samo wydanie, MIT, zatwierdzona 2026-11-30) dodaje okna dokowane; włącza je tylko edytor.
- `imguizmo` 1.10 (MIT, Cedric Guillemet; zależy tylko od Dear ImGui, biblioteka statyczna): uchwyty edytora poziomów ([editor.md](editor.md)), zatwierdzone 2026-11-17. Linkuje ją tylko `poligon_editor`, który jest po stronie narzędzi.
- `recastnavigation` 1.6.0 (zlib, Mikko Mononen; zależy tylko od biblioteki standardowej C++; biblioteka statyczna): siatki nawigacji (`poligon/world/navigation.h`), zatwierdzona 2026-11-30, licencja przeczytana u źródła tego samego dnia. `poligon_world` łączy tylko Recast i Detour; ich typy zostają w `navigation.cpp`.
- `rmlui` 6.3 (MIT; przynosi itlib 1.12.2 i robin-hood-hashing 3.11.5, oba MIT) z `freetype` 2.14.3 bez funkcji (licencja FreeType, wybrana zamiast jej GPLv2, wymaga wzmianki w dokumentacji; zbudowany bez brotli, bzip2, libpng i zlib; w środku moduł gzip na zlib oraz sterowniki BDF i PCF na licencji w stylu X11): interfejs gry ([ui.md](ui.md)), zatwierdzony 2026-12-02, licencje przeczytane w zainstalowanych paczkach. `poligon_ui` łączy `RmlUi::RmlUi`; `RmlUi::Debugger` z czcionką Courier Prime na SIL Open Font License (dopuszczonej dla czcionek 2026-12-02) łączy tylko edytor.
- `ozz-animation` 0.17.0 (MIT; zależy tylko od biblioteki standardowej C++): animacja szkieletowa. Nie ma go w katalogu vcpkg, więc repozytorium niesie własny mały opis paczki w `ports/ozz-animation` (zarejestrowany w `vcpkg-configuration.json`), przypięty do wydania wersją i sumą kontrolną. Budowane są same biblioteki, jako DLL (jako statyczne nie dają się połączyć z budową AddressSanitizer): bez narzędzi, importerów i przykładów.
- `joltphysics` 5.6.0 (MIT; zależy tylko od biblioteki standardowej C++): fizyka. Budowany z naszego portu nakładkowego w `ports/joltphysics`, tak jak ozz z `ports/ozz-animation`: kopia portu z katalogu vcpkg tego samego wydania z `DOUBLE_PRECISION=ON` (pozycje w świecie w double, patrz physics.md); kod Jolta bez zmian.
- `assimp` (BSD-3; ciągnie kubazip, pugixml i rapidjson na MIT, poly2tri na BSD-3, minizip i zlib na zlib, polyclipping i utfcpp na Boost; vcpkg wymienia też ISC dla dołączonej części).
- `glm` (do wyboru MIT albo „Happy Bunny"; korzystamy na MIT).
- `flecs` (MIT; w środku fragmenty na BSD-2, MIT i jeden w domenie publicznej).
- `sdl3` 3.4.18 (zlib, z częściami na MIT, Apache 2.0 i BSD-3) z cechą `vulkan`: wersja zmieniona, nie oryginalny SDL, budowana z naszego portu nakładkowego w `ports/sdl3`: kopia portu z katalogu vcpkg dla tego samego wydania plus `d3d12-descriptor-heaps.patch` (poprawka backendu Direct3D 12, zgłoszenie https://github.com/libsdl-org/SDL/issues/16369) i `d3d12-sampler-tables.patch` (mniej zapisywanych samplerów); nagłówek każdej łatki mówi, co zmienia, a [rendering.md](rendering.md) dlaczego. Licencja zlib wymaga wyraźnego oznaczenia zmienionej wersji: nagłówek łatki, `THIRD_PARTY_LICENSES.md`, ta linia i `SDL_GetRevision()`, które zwraca `vcpkg-poligon-N`. Gra, która ma `../poligon/ports` w swoim `vcpkg-configuration.json`, dostaje tę samą bibliotekę, a `tools\package.ps1` ją pakuje, bo kopiuje biblioteki DLL z `build\release\bin`.
- Obecne poza tym: `stb` (MIT lub domena publiczna), `directx-dxc` jako narzędzie budowania (NCSA; nic z niego nie jest linkowane ani dołączane do gry).

## Gra poza repozytorium

Gra we własnym repozytorium dodaje Poligon przez `add_subdirectory`; budują się wtedy tylko biblioteki silnika (zob. Opcje budowy), a gra linkuje `poligon_runtime`.

```
my_game/
  CMakeLists.txt
  vcpkg.json
  vcpkg-configuration.json
  main.cpp
poligon/            (to repozytorium, obok: klon albo submoduł git)
```

`CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.28)
project(my_game LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Programy i DLL silnika w jednym folderze, żeby gra startowała stamtąd.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

set(POLIGON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../poligon" CACHE PATH "Poligon's repository")
add_subdirectory(${POLIGON_DIR} poligon)

enable_testing()
add_executable(my_game main.cpp)
target_link_libraries(my_game PRIVATE poligon_runtime)  # poligon_engine dla narzędzi, które wypiekają
add_test(NAME my_game_runs COMMAND my_game --headless --ticks 60)
```

`vcpkg-configuration.json` (własne porty Poligonu: Jolt w podwójnej precyzji, ozz-animation):

```json
{
  "overlay-ports": [
    "../poligon/ports"
  ]
}
```

`vcpkg.json`: `vcpkg.json` Poligonu pod inną nazwą, z tym samym `builtin-baseline` i tymi samymi zależnościami, a pod nimi własne zależności gry:

```json
{
  "name": "my-game",
  "version": "1.0.0",
  "builtin-baseline": "e456309491fd875487bf02b8a0dca76c1b1b00cc",
  "dependencies": [
    {
      "name": "sdl3",
      "features": [
        "vulkan"
      ]
    },
    "stb",
    "flecs",
    "glm",
    "assimp",
    "ozz-animation",
    "joltphysics",
    "recastnavigation",
    {
      "name": "imgui",
      "features": [
        "docking-experimental",
        "sdl3-binding",
        "sdlgpu3-binding"
      ]
    },
    {
      "name": "directx-dxc",
      "host": true
    }
  ]
}
```

Konfiguracja z toolchainem vcpkg, tak jak w konfiguracjach Poligonu (`CMAKE_TOOLCHAIN_FILE` = `%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake`, `VCPKG_TARGET_TRIPLET=x64-windows`), w środowisku z `tools\dev_env.ps1`. Plik `CMakePresets.json` jak w Poligonie oszczędza pisania.

- Gdy zmienia się `vcpkg.json` Poligonu (nowa biblioteka, inny baseline), plik gry musi zmienić się tak samo. Gra buduje silnik ze źródeł, poniżej minuty w Debug na maszynie z GTX 980 (12 procesorów logicznych). Paczka deweloperska opisana niżej nie potrzebuje żadnego z tych dwóch.
- Shadery silnika kompiluje DXC w czasie jego budowy, więc gra potrzebuje `directx-dxc` jak Poligon (tylko jako narzędzie budowy).
- Własne opcje wiersza poleceń gry: `ParseCommandLine` z ich listą ([game_loop.md](game_loop.md)).

- Najprościej: `poligon new FOLDER` robi taką grę ze wszystkim w środku, budowaną na `build/dev` tego repozytorium (które samo jest paczką) albo na paczce poligon-dev: [project.md](project.md).

## Paczka deweloperska (poligon-dev)

`tools\package_dev.ps1 [-Install]` tworzy `build\release_package\poligon-dev-WERSJA-windows-x64.zip` (300 MB, po rozpakowaniu 1,4 GB; zmierzone dla 0.2.0), gdzie WERSJA to ta z `project()` w `CMakeLists.txt`, jedynego miejsca, które trzyma wersję silnika (także w `poligon-version.txt` paczki i każdego folderu buildu). `-Install` kładzie ją potem do `C:\Poligon\WERSJA` (`poligon install`; nigdy na folder, który już jest): wersje obok siebie i przenoszenie gry między nimi są w [project.md](project.md), Wersje silnika. Z nią gra buduje się bez źródeł Poligonu i bez vcpkg, na samym Visual Studio 2022:

```cmake
find_package(poligon CONFIG REQUIRED)
add_executable(my_game main.cpp)
target_link_libraries(my_game PRIVATE poligon_runtime)   # poligon_engine dla narzędzi, które gotują
poligon_copy_runtime(my_game)                            # biblioteki DLL obok programu
```

konfigurowana z `-DCMAKE_PREFIX_PATH=<rozpakowany folder>`, bez pliku toolchain. `find_package` bierze każdą wersję od żądanej w górę (`AnyNewerVersion`): na jakiej wersji stoi gra, mówi wiersz `engine` jej pliku projektu, nie to miejsce. Cele mają te same nazwy co przy `add_subdirectory`, więc gra przechodzi na paczkę przez zamianę tej jednej linii i dopisanie `poligon_copy_runtime`. Kompletna gra tego rodzaju to `example_game\` w paczce (`tools\package_dev\example_game`).

| Budowa gry | Biblioteki |
|---|---|
| `Debug` | `lib\debug` |
| `RelWithDebInfo`, `Release`, `MinSizeRel` | `lib\release` |
| `RelWithDebInfo` z `-DPOLIGON_ASAN=ON` | `lib\asan`; `find_package` włącza `/fsanitize=address` dla folderu gry, bo kodu z sanitizerem i bez nie wolno mieszać; Debug jest odrzucany |

- `deps\` trzyma każdą bibliotekę, którą linkuje silnik, z naszym zmienionym SDL, bez plików `.pdb` i bez kompilatora shaderów. `find_package` używa tylko ich, cokolwiek innego ma gra, bo silnik był zbudowany właśnie z nimi. Gra, która sama używa vcpkg do własnych bibliotek, zachowuje manifest dla nich.
- `tools\`: `asset_cooker`, `impostor_baker`, `model_viewer`, `image_tool`, `terrain_tool`, `image_compare`, `state_compare`, `editor`, `poligon` (nowe projekty gier; w CMake to program `poligon_tool`), w wersji release, z bibliotekami DLL. W CMake są programami o tych nazwach, więc `$<TARGET_FILE:asset_cooker>` działa jak przy `add_subdirectory`.
- Biblioteki mają informację debugowania w środku (`/Z7`, konfiguracje `package-*`): `poligon_build_options` linkuje z `/WX`, a biblioteka statyczna z osobnym `.pdb` zatrzymałaby linkowanie gry ostrzeżeniem o brakującym pliku.
- Biblioteki DLL AddressSanitizera nie ma w paczce: `poligon_copy_runtime` bierze ją z używanego kompilatora, ze środowiska Visual Studio.
- Własne shadery gry ([shaders.md](shaders.md)): paczka ma `tools\poligon_shader_tool.exe`, bibliotekę HLSL (`include\poligon\shaders`), pliki wejściowe silnika (`shaders\internal`) oraz `poligon_add_material_shader` i `poligon_add_render_pass_shader`, i `dxcompiler.dll` z DXC obok narzędzia, który sam podpisuje shadery (bez `dxil.dll`; decyzja 8 w shaders.md). `-DPOLIGON_DXC_DIR=<folder z dxcompiler.dll>` używa innego DXC.
- Ograniczenia: tylko MSVC x64, w wersji, która zbudowała paczkę, lub nowszej. Narzędzi nie ma w wersji Debug ani z AddressSanitizerem.
- Co sprawdza skrypt: `example_game` buduje się z folderu paczki, bez vcpkg, w `Debug`, `RelWithDebInfo`, `Release` i z `POLIGON_ASAN`, i uruchamia się (renderer, flecs, fizyka, shader materiału i przebieg zbudowane narzędziem shaderów z paczki, narzędzie na `poligon_engine`, `image_compare` z paczki). `check.ps1` paczki nie buduje: skrypt trzeba uruchomić po zmianie celów, `cmake/PoligonInstall.cmake` lub zależności.

## Paczki wydania

`tools\package.ps1` buduje konfigurację `release` i pakuje
`build\release_package\poligon-WERSJA-windows-x64.zip`: `forest_scene`, `toy`, `model_viewer`,
`asset_cooker`, wszystkie przykłady, DLL z `build\release\bin`, `assets.txt` i `forest.level`
sceny `forest_scene`, `LICENSE`, `THIRD_PARTY_LICENSES.md`, teksty licencji bibliotek
(`licenses\`, z plików `copyright` vcpkg i z nagłówków shaderów z cudzym kodem) i `README.txt`.
Bez testów i bez plików `.pdb` (raporty awarii z wydanej kopii pokazują wtedy adresy bez nazw
funkcji).

- `dxcompiler.dll` nie jest potrzebny: shadery są kompilowane przy budowaniu i wbudowane
  (`dumpbin /dependents` po wszystkich programach i DLL wersji 0.1.0 nie wymienia DXC).
- Środowisko uruchomieniowe C++ jest linkowane dynamicznie (`/MD`, tak jak triplet `x64-windows`
  vcpkg buduje każdą bibliotekę): programy potrzebują `msvcp140.dll`, `vcruntime140.dll` i
  `vcruntime140_1.dll` z Microsoft Visual C++ Redistributable, który `README.txt` wymienia z
  odnośnikiem do pobrania. Linkowanie statyczne wymagałoby przebudowania każdej biblioteki
  statycznym tripletem i zmiany naszych portów DLL (Jolt, ozz-animation), a każdy DLL niósłby
  własną kopię środowiska; pakiet redystrybucyjny jest już na większości komputerów z Windows.

`tools\package_assets.ps1 [-Version X.Y.Z] [-Exclude NAZWY] [-Zip]` (bez niej wersja silnika) robi archiwum zasobów
(zob. [assets.md](assets.md)).

## Układ silnika

Silnik to zestaw bibliotek statycznych, po jednej na obszar. Każdy obszar ma nagłówki publiczne w `engine/include/poligon/<obszar>/` (dołączane jako `poligon/<obszar>/<nazwa>.h`), źródła w `engine/src/<obszar>/`, z osobnym folderem na każdy moduł tam, gdzie obszar ma ich kilka, i własny `CMakeLists.txt`.

| Biblioteka | Obszar | Moduły (foldery w `engine/src/<obszar>/`) | Może używać |
|---|---|---|---|
| `poligon_core` | `core` | `app` (pętla gry, zegar, wiersz poleceń, wersja), `platform` (zdarzenia, błędy, raporty awarii), `input`, `image` (obrazy, kompresja blokowa) | niczego naszego |
| `poligon_ecs` | `ecs` | ustawienia flecs, zrzut i hash stanu | core |
| `poligon_render` | `render` | `renderer` (publiczne API i klatka, cele renderowania, potoki, rysowanie; stan w `renderer_internal.h`), `resources` (siatki, tekstury, teren, impostory, przesyłanie, szum chmur; dla każdej funkcji prywatny nagłówek stanu i jego plik: `overlay_state.h` z `overlay.cpp` i `fonts.cpp`, `decal_state.h` z `decals.cpp`, `particle_state.h` z `particles.cpp`; `dynamic_buffer.cpp` dla buforów napełnianych w każdej klatce), `passes` (po pliku na przebieg klatki, w tym `decal_pass.cpp`, `particle_pass.cpp`, `overlay_pass.cpp`), `settings` (presety, plik ustawień obrazu), `shaders/<grupa>` | core |
| `poligon_animation` | `animation` | `runtime`: szkielety, odtwarzacze, archiwa | core |
| `poligon_animation_build` | `animation` | `build`: budowanie zestawów z klipów (strona narzędzi) | core, animation |
| `poligon_physics` | `physics` | ciała, postacie, promienie, bryły na kościach | core |
| `poligon_audio` | `audio` | dźwięki w świecie na SDL3_mixer ([audio.md](audio.md)) | core |
| `poligon_assets` | `assets` | `runtime`: wczytywanie wypieczonych assetów po nazwie, modele na karcie | core, render, animation |
| `poligon_assets_cook` | `assets` | `cook`: pliki modeli (Assimp), lista assetów, wypiekanie, pakowanie (strona narzędzi) | core, render, animation, assets |
| `poligon_world` | `world` | `terrain` (z przesłanianiem nieba, mapami lądu i regułami na nich w `terrain_maps.cpp`), `vegetation` (z regułami sadzenia, roślinami z kodu, wydeptywaniem), `water`, `level` (poziomy i `LevelLand`), `streaming`, `navigation`, `particles` (emiter), `footprints` | core, render, animation, assets, physics |
| `poligon_world_build` | `world` | `build`: źródła lądu (ogólny import w `land_import.cpp`, generator terenu w `build/generator`: po pliku na etap, duża skala, mała skala i mapy), ląd cięty z całych map i wypiekanie świata poziomu (strona narzędzi) | core, render, animation, assets, physics, world |
| `poligon_debug` | `debug` | okna debug, swobodna kamera | core, render, ecs |
| `poligon_ui` | `ui` | HUD i menu gry na RmlUi ([ui.md](ui.md)) | core, render |
| `poligon_editor` | `editor` | edytor poziomów: `EditorDocument` i jego okna ([editor.md](editor.md)); strona narzędzi | każdy obszar wyżej i scene |
| `poligon_scene` | `scene` | encje rysowane i symulowane przez systemy sceny, poziomy i prefaby jako tekst, `Application` ([scene.md](scene.md)); nie ma jej w `poligon_runtime` | każdy obszar wyżej |
| `poligon_dev` | `engine/dev` | wszystko powyżej jako jeden DLL, dla edytora i modułów gier podczas pracy ([project.md](project.md)); wydana gra go nie używa | każdy obszar |

- Strona narzędzi (`poligon_animation_build`, `poligon_assets_cook`, `poligon_world_build`, nagłówki `animation_build.h`, `model_import.h`, `cooking.h`, `land_import.h`) to to, bez czego wydana gra może się obejść: wczytuje tylko wypieczone assety. `poligon_runtime` łączy biblioteki strony gry i używa jej gra toy, więc każdy check dowodzi, że linkują się bez Assimp i bez części ozz do budowania. `poligon_engine` łączy wszystko, dla narzędzi, testów i przykładów.
- `tools/check_layers.ps1` zgłasza też błąd, gdy biblioteka strony gry dołącza nagłówek strony narzędzi.
- Kolumnę „może używać” trzyma `tools/engine_areas.ps1`, a sprawdza przy każdym `tools/check.ps1` skrypt `tools/check_layers.ps1`, który czyta każde dołączenie (wszystkie nagłówki leżą w jednym folderze, więc złe dołączenie i tak by się skompilowało). Renderer na przykład nic nie wie o świecie: wydeptana ziemia i przesłanianie nieba docierają do niego jako `GroundMap` przez interfejs `GroundMapSource`.
- Shadery są pogrupowane według tego, co rysują: `mesh`, `terrain`, `vegetation` (impostory), `sky` (niebo i chmury), `water`, `post` (przebiegi pełnoekranowe); `shaders/common` trzyma pliki dołączane przez kilka shaderów.

## Dodawanie rzeczy

- Kod silnika: plik w folderze obszaru (`engine/src/<obszar>/<moduł>/`), wpisany do `CMakeLists.txt` tego obszaru; nagłówek publiczny w `engine/include/poligon/<obszar>/`. Nowy obszar wymaga wpisu w `engine/CMakeLists.txt` i w `tools/engine_areas.ps1`.

- Test: najpierw przeczytaj Testy równolegle i Tanie testy powyżej. Plik `tests/<obszar>/<nazwa>.cpp` (obszar silnika, który sprawdza), w nim `test::Expect(warunek, "opis")` z `tests/test_support.h` i `return test::ExitCode();` na końcu `main`, oraz wpis w `tests/<obszar>/CMakeLists.txt`: `poligon_add_test(<nazwa>)` albo `poligon_add_render_test(<nazwa>)` dla testu, który renderuje (uruchamia się wtedy raz na backend z warstwą diagnostyczną i dostaje backend jako pierwszy argument).
- Przykład: `examples/<obszar>/<nazwa>/main.cpp` i wpis `poligon_add_example(<nazwa>)` w `examples/<obszar>/CMakeLists.txt`. Każdy przykład jest też testem; argumenty po nazwie są przekazywane przy uruchomieniu.

# Assety i poziomy

Jak gra nazywa, przygotowuje i wczytuje swoje tekstury i modele, jak z modeli powstają rośliny, oraz plik poziomu.

Nagłówki: `poligon/assets/assets.h` (wczytywanie), `poligon/assets/cooking.h` (lista, wypiekanie, pakowanie; strona narzędzi), `poligon/core/texture_compression.h`, `poligon/world/plants.h`, `poligon/world/level.h`. Narzędzie: `asset_cooker`. Przykłady: `examples/assets/assets`, `examples/core/texture_compression`, `examples/world/level`. Test: `tests/assets/assets_test.cpp`.

**Stan (ustalone 2026-10-14, zbudowane od 2026-10-15 do 2026-10-17, w całości):** jedna lista nazywa każdy asset z jego źródłem i ustawieniami; wypiekacz zamienia źródła w szybko wczytujące się pliki ze skompresowanymi teksturami; gra wczytuje po nazwie przez jedną bibliotekę, z folderu wypieczonego albo z archiwum; rośliny z modeli robi silnik; plik poziomu trzyma ustawienia terenu, start gracza, rzeczy postawione ręcznie i reguły sadzenia ([vegetation.md](vegetation.md)). Klipy animacji są wypiekane gotowe, jako archiwum ozz-animation. Folder danych został podzielony na połówki źródłową i wypieczoną 2026-10-16 (zob. niżej).

## Folder danych

Dane gry leżą poza repozytorium, w `poligon-assets` obok folderu projektu, w dwóch połówkach:

- `source/`: to, na co wskazują linie `source` listy assetów, względem niego. Pobrane pliki (`polyhaven/`, `ambientcg/`, `sketchfab/`, `khronos/`), pliki zrobione naszymi narzędziami (`generated/` drzewa, `lods/` prostsze poziomy, `impostors/`, `prepared/` naprawione tekstury) i dane wysokości (`terrain/`).
- `cooked/`: to, co zapisuje wypiekacz i wczytuje gra. Można go w każdej chwili usunąć; następne uruchomienie wypiecze go od nowa.

Obok są foldery robocze, które nie są danymi gry: `previews/` i `thumbnails/` (obrazki do oceny), `tools/` (EZ-Tree i three.js dla make_tree.mjs), `superseded/` (stare wersje zachowane do porównań). Wygenerowany teren `forest_scene` to pamięć podręczna w `build/terrain_cache`.

## Lista assetów

Shadery materiałów (assety `shader`, bloki `material` modeli z `material_shader`, `parameter`, `material_texture`) i `channels` tekstur opisuje [shaders.md](shaders.md), Lista assetów i tekstury. Dźwięki (`sound NAME` z `source FILE.wav` albo `.ogg`, kopiowane bez zmian) opisuje [audio.md](audio.md).

Plik tekstowy w repozytorium, w stylu pliku ustawień obrazu (przykład: `tools/forest_scene/assets.txt`):

```
poligon-assets 1

texture ground/forest_floor_color
source polyhaven/textures/forrest_ground_01/forrest_ground_01_diff_2k.jpg
format bc1

model trees/pine
source generated/pine/pine.gltf
lod lods/pine/lod1/pine.gltf
lod lods/pine/lod2/pine.gltf
impostor impostors/pine.impostor
```

- Wiersz `texture NAZWA` albo `model NAZWA` zaczyna asset; wiersze po nim go ustawiają. Nazwy składają się z liter, cyfr, `_ - . /` i nie mogą wyjść poza folder; ścieżki są względne wobec folderu źródeł.
- Ustawienia tekstury: `source`, `format` (`bc1` kolor, `bc3` kolor z przezroczystością, `bc4` jeden kanał, `bc5` mapa normalnych, `rgba8` bez kompresji), `color 0|1` (kolory sRGB albo dane), `cutout` (próg alfy, dla mipmap zachowujących pokrycie), `max_size` (większe obrazy są połowione, aż się zmieszczą).
- Ustawienia modelu: `source` (dowolny format czytany przez Assimp), `lod` (prostsze poziomy, od najdokładniejszego; ich węzły są dopasowywane do pełnego modelu po nazwie), `impostor` (plik wypalony przez `impostor_baker` albo `impostor bake`: cooker wypieka go sam, zob. niżej), `max_size` (największy rozmiar tekstur modelu), `root_motion STAW` (ruch korzenia jego klipów wzięty z tego stawu, reszta linii; z `root_motion_vertical 1` także w górę i w dół, `root_motion_turn 0` bez obrotów; zob. [animation.md](animation.md)), `occlusion_direct` (0 do 1, dla wszystkich materiałów modelu: jaka część ich map zacienienia ściemnia też światło bezpośrednie, zob. `Material::occlusion_direct` w [rendering.md](rendering.md)), `keep_joint NAZWA` albo `keep_joint *` (kości bez wierzchołków zostawione w szkielecie: miejsce kamery, uchwyt broni; patrz [animation.md](animation.md)).
- `blend_as_cutout NAZWA` (model, może się powtarzać): materiał oznaczony w pliku jako glTF `BLEND` jest gotowany zamiast tego jako wycięcie 0,5, po nazwie (reszta wiersza, ze spacjami; `*` dla wszystkich). Wiele plików ma liście zapisane jako `BLEND`, a części mieszane rysują się po jednej, sortowane, więc liście nie mogą się mieszać. Nazwa, której model nie ma, to błąd.
- Nieznane słowo, brak źródła, nazwa użyta dwa razy albo ustawienie złego rodzaju to błąd z numerem wiersza (`LoadAssetList`, `ParseAssetList`).


### Impostory wypiekane przez cooker

```
model veg/aspen
source veg/aspen/lod0.gltf
material Leaves
material_shader leaves
material_texture thickness from normal channels a format bc4 color 0
impostor bake
impostor_frames 8           # obrazów na bok, 2 do 32 (domyślnie 8)
impostor_size 128           # pikseli każdego, 8 do 4096, klatki razy rozmiar najwyżej 8192 (domyślnie 128)
impostor_keep_origin 1      # jak --keep-origin w impostor_baker (domyślnie 0)
```

- `impostor bake` każe cookerowi wypiec impostor samemu, żeby powstał z shaderami materiałów, parametrami i teksturami (także z kanałów), które lista daje modelowi: `impostor_baker` czyta sam plik modelu i wypieka zwykłymi materiałami. Po ugotowaniu wszystkich assetów listy cooker wczytuje każdy taki model z folderu ugotowanego tak jak gra (`AssetLibrary::LoadModel`), wypieka go na niewidocznym rendererze (`BakeModelImpostor` w `poligon/assets/model.h`, którego używa też `impostor_baker`) i zapisuje impostor do pliku modelu. Shader materiału z własnymi wartościami dostaje trzeci obraz ([shaders.md](shaders.md), Impostory).
- Jest wypiekany od nowa za każdym gotowaniem modelu: gdy zmieni się plik modelu, prostszy poziom, obraz albo shader jego materiałów albo lista. W źródłach nie ma pliku `.impostor`. Model, którego wypiekanie się nie uda, jest usuwany z folderu ugotowanego i zgłaszany, więc następne gotowanie zrobi go od nowa.
- To, co robi `Surface` shadera, jest ustalane przy wypiekaniu, z parametrów listy albo `kMaterialDefaults` shadera: wartości podane później (`PlantSettings::shader_parameters`, `Renderer::SetMaterialShaderParameter`) nie trafiają do obrazów. To, co czyta jego `Light`, jest czytane przy rysowaniu impostora, więc te wartości do niego trafiają.
- `CookAssets` bierze renderer programu, jeśli program go ma (`forest_scene` podaje swój), i na nim wypieka; inaczej robi własny na czas wypiekania i go zamyka. Jeden proces nie powinien trzymać dwóch rendererów, a Direct3D 12 odmawia urządzenia z warstwą debugowania po urządzeniu bez niej w tym samym procesie.
- Test: `tests/world/impostor_cook_test.cpp` (skrzynka z shaderem materiału i parametrem z listy: ugotowany impostor jest oświetlony przez `Light` shadera z tą samą własną wartością co siatka; drugie gotowanie niczego nie wypieka).

## Wypiekanie

- `CookAssets(list, list_path, source_folder, cooked_folder)` zapisuje jeden plik na asset, nazwany od niego (`trees/pine` staje się `trees/pine.pmodel`, `ground/forest_floor_color` staje się `ground/forest_floor_color.ptex`). Asset jest wypiekany ponownie tylko wtedy, gdy jego plik nie istnieje albo jest starszy od listy lub któregoś źródła, albo gdy zmienił się sam wypiekacz (`kCookVersion` w `cook_version.txt`). Nieudany asset jest zgłaszany, a reszta idzie dalej. `forest_scene` wypieka przy starcie: 31 assetów w 15 s za pierwszym razem, potem nic.
- `asset_cooker LISTA FOLDER_ŹRÓDEŁ FOLDER_WYPIECZONY [--level POZIOM [--terrain-cache FOLDER]] [--pack ARCHIWUM]` robi to samo z wiersza poleceń; `--level` wypieka też strumieniowany świat, który wskazuje poziom (`CookLevelWorld`, patrz [streaming.md](streaming.md)): ląd jest generowany (trzymany w pamięci podręcznej terenu), wagi jego warstw podłoża robione z bloków `ground` poziomu, a całość cięta na pliki łat `NAZWA/X_Z.ppatch` z opisem `NAZWA.pworld`. Wypiekany jest od nowa tylko wtedy, gdy zmienią się ustawienia generatora, warstwy podłoża albo rozmiar łaty.
- Tekstury (`.ptex`, `SaveCompressedImage`): kompresja blokowa przez stb_dxt (domena publiczna / MIT) z wszystkimi mipmapami, liczonymi tak jak w `Renderer::CreateTexture` (z zachowaniem pokrycia dla wycinanych alfą); łańcuchy skompresowane kończą się na 4 × 4, bo Direct3D 12 nie umie kopiować ich mniejszych poziomów. Rozmiary muszą być wielokrotnością 4.
- Modele (`.pmodel`): siatki, instancje, materiały, szkielet, klipy animacji zbudowane przez ozz-animation i zapisane jako jego archiwum (`AnimationSet::SaveArchive`; gra wczytuje je gotowe do odtwarzania, bez budowania, jako `LoadedModel::animations`, a `model.animations` zostaje puste), wartości każdego materiału (z emisją i zestawem UV mapy okluzji) i to, którymi teksturami modelu jest jego pięć obrazów (kolor BC1 albo BC3 dla wycinanych; mapa normalnych BC5; okluzja-szorstkość-metaliczność BC1; emisja BC1; okluzja BC4), siatki prostszych poziomów i dwa obrazy impostora (BC3). Mapy normalnych trzymają tylko x i y; shadery odtwarzają z (`ApplyNormalMap` w `poligon/material.hlsli`, `SampleTerrainLayers` w `poligon/terrain.hlsli`), co działa też dla map nieskompresowanych.
- Format 3 pliku `.pmodel` (wersja gotowania 4): wierzchołki niosą drugi zestaw współrzędnych tekstury (`uv1`), materiały własny obraz okluzji i jego zestaw UV. Pliki w formacie 2 dalej się wczytują: ich wierzchołki dostają `uv1 = uv`, materiały nie mają obrazu okluzji, a impostory okluzji. Import bierze glTF `occlusionTexture` (u Assimp tekstura lightmap, w innych formatach ambient occlusion) z zestawem, którym jest czytana (`AI_MATKEY_UVWSRC`, sprawdzone na pliku przez `tests/render/occlusion_map_test.cpp`): w obrazie ORM i czytana pierwszym zestawem jest jego czerwonym kanałem (`occlusion_in_orm`), inaczej osobnym obrazem (`ModelMaterial::occlusion_texture`, `occlusion_uv_set`); zestawy powyżej 1 są pomijane z ostrzeżeniem. Wcześniej obraz okluzji inny niż ORM był pomijany.
- Format 4 pliku `.pmodel` (wersja gotowania 5): materiały niosą `occlusion_direct`. Pliki w formatach 3 i 2 dalej się wczytują z 0.
- Format 5 pliku `.pmodel` (wersja gotowania 6): materiały niosą `blend`. Starsze pliki dalej się wczytują, tak jak je ugotowano: materiał glTF `BLEND` zostaje w nich wycięciem 0,5, dopóki nie zostanie ugotowany ponownie, co nowa wersja gotowania robi sama dla wszystkiego z listy assetów.
- Format 6 pliku `.pmodel` (wersja gotowania 7, 2026-11-03): modele dzielą tekstury. Plik modelu nie trzyma już obrazów: każdy obraz modelu jest kompresowany raz do własnego pliku tekstury, `shared_textures/`, 32 cyfry szesnastkowe i `.ptex`, a nazwa to dwa 64-bitowe skróty (FNV-1a bajt po bajcie i finalizator MurmurHash3 po słowach 8-bajtowych) wersji gotowania, ustawień kompresji (format, kolor albo dane, pokrycie wycięcia, `max_size`) i zdekodowanych pikseli. Ten sam obraz ugotowany tak samo ma więc jedną nazwę, którykolwiek model go używa: z jednego pliku, z kopii pod inną nazwą albo ze środka pliku modelu (GLB, data URI); dwa różne obrazy dostają jedną nazwę tylko wtedy, gdy zderzą się oba skróty. Ten sam obraz jako wycięcie i jako zwykły kolor daje dwie tekstury, bo ich kompresja jest inna. Plik modelu zaczyna się od nagłówka (`ModelFileHead`, `asset_format.h`): tekstury, których używa, i pliki obrazów, z których je ugotowano, względem folderu źródeł; każde miejsce materiału trzyma indeks na tej liście. Pliki w formacie 5 i starsze dalej się wczytują, z obrazami w środku, jako własne tekstury.
- Co jest gotowane od nowa: model także wtedy, gdy któryś z jego plików obrazów jest nowszy od ugotowanego pliku, i gdy brakuje któregoś z jego plików tekstur. Tekstura już ugotowana nie jest kompresowana drugi raz; zapis idzie pod tymczasową nazwą, potem zmiana nazwy, żeby przerwane gotowanie nie zostawiło uszkodzonej tekstury. Po gotowaniu znikają tekstury, których nie wskazuje już żaden `.pmodel` folderu (zostały po zmienionych obrazach); tekstury modeli innych list ugotowanych do tego samego folderu zostają, tak samo łaty lądu. Nazwy assetów nie mogą zaczynać się od `shared_textures/`.
- `CookReport` i log `asset_cooker`: `textures_cooked` (skompresowane teraz), `textures_reused` (zastane ugotowane: przez inny model tego przebiegu albo przez wcześniejszy przebieg), `textures_removed`; `shared_texture_count` i `shared_texture_bytes` dla wszystkich modeli listy oraz `texture_bytes_as_copies`, czyli ile zajęłyby z kopią dla każdego modelu, który ich używa. Bajty pliku tekstury to tyle, ile zajmuje ona na karcie (bez nagłówka pliku).
- Materiał mieszany (`ModelMaterial::blend`, z `alphaMode` `BLEND` w glTF, próg 0): alfa to `baseColorFactor` razy alfa tekstury; obraz koloru jest w BC3, także gdy alfa pochodzi z samego współczynnika, a mipmapy są zwykłe (zachowujące pokrycie są dla wycięć). Inne formaty nie mają trybu alfy: tekstury FBX i OBJ z przezroczystością dalej są brane za wycięcia ([rendering.md](rendering.md)).
- `CookReport::blended_materials` i log `asset_cooker` wymieniają każdy materiał mieszany modeli ugotowanych w tym przebiegu (`asset_cooker: blended material: huts/hut: Window`) i ich liczbę; modele aktualne nie są wymieniane. Wszystkie źródła w `poligon-assets` policzono 2026-11-02: 56 plików glTF, żadnego materiału `BLEND`, więc w `forest_scene` nic się nie zmienia.
- Rozmiary: 31 assetów `forest_scene` zajmuje po wypieczeniu 225 MB. Skompresowane warstwy podłoża znów pozwalają na tekstury warstw 2048 pikseli, a klatka przyspieszyła (15,3 do 13,9 ms na starcie w high), bo karta czyta mniej pamięci.
- `PackAssets(cooked_folder, archive)` pakuje folder w jeden plik dla wydanej gry: `POLIPAK1`, tabela (64-bitowy skrót FNV-1a nazwy, przesunięcie, rozmiar), potem pliki. Nazwy nie są zapisywane i nic nie jest szyfrowane (wybór autora z 2026-10-14: odstrasza przypadkowe ręce, jak archiwa theHunter). Kopiuje pliki jeden po drugim, a `AssetLibrary` przy otwieraniu archiwum czyta tylko tabelę, a każdy plik dopiero, gdy jest potrzebny (od 2026-10-26; wcześniej całe archiwum siedziało w pamięci, co przy setkach megabajtów łat strumieniowanego świata odpada). Odczyty mogą przychodzić z kilku wątków naraz.

## Wczytywanie po nazwie

```cpp
poligon::AssetLibrary library;
library.Open("../poligon-assets/cooked", error);  // folder wypieczony albo archiwum
const poligon::LoadedModel* pine = library.LoadModel(renderer, "trees/pine", error);
poligon::TextureHandle floor = library.LoadTexture(renderer, "ground/forest_floor_color", error);
const poligon::CompressedImage* layer = library.LoadImage("ground/litter_color", error);  // np. do tablic tekstur
```

- Drugie wczytanie tej samej nazwy daje ten sam obiekt. Brakujący albo uszkodzony asset nic nie zwraca i ustawia `error`.
- `LoadedModel` trzyma dane modelu (wierzchołki dla fizyki i rozstawiania, szkielet, klipy), jego `RenderModel`, siatki prostszych poziomów (także ze szkieletem, pozowane szkieletem pełnego modelu) i impostor. `MakeMeshLodGroup(loaded, instance, distances)` zamienia jedną siatkę i jej prostsze poziomy w `MeshLodGroup` dla `Renderer::DrawMesh` lub `DrawSkinnedMesh` (patrz rendering.md).
- `Renderer::CreateTexture(const CompressedImage&)` i `CreateTextureArray(const CompressedImage*, count)` przyjmują wypieczone obrazy tak, jak są; `CreateImpostor` ma wersję dla skompresowanych obrazów.
- `Open({folder_albo_archiwum, ...}, error)` otwiera kilka folderów wypieczonych albo archiwów jako jedną bibliotekę: plik jest brany z pierwszego, które go ma. Modele ich wszystkich dzielą tekstury, bo wspólna tekstura ma tę samą nazwę w każdym folderze, do którego ją ugotowano (gra, której rośliny i obiekty są gotowane z dwóch list do dwóch folderów, otwiera oba w jednej bibliotece).

### Wspólne tekstury i zwalnianie modeli

- Tekstury wczytanego modelu są wspólne z każdym wczytanym modelem, który używa tej samej ugotowanej tekstury: materiały obu mają ten sam `TextureHandle`. Tekstura jest czytana raz, przez wątek ładowania (albo `LoadModel`), który pierwszy jej potrzebuje, wysyłana na kartę z pierwszym w kolejności zleceń modelem, który jej używa, i liczy wczytane modele, które jej używają.
- `UnloadModel(renderer, name)` zwalnia siatki modelu, prostsze poziomy i impostor oraz te jego tekstury, których nie używa żaden inny wczytany model; tekstura, na którą czeka zlecony model, zostaje dla niego na karcie. `LoadedModel` i jego uchwyty nie mogą być potem używane (`Vegetation` albo rodzaj rośliny z niego zrobiony idą pierwsze); nie między `BeginFrame` a `EndFrame`. Zwraca false dla modelu niewczytanego, a model zlecony i jeszcze niewysłany to błąd krytyczny. Zwolniony model można znów zlecić albo wczytać. Gra, która przechodzi do innego poziomu, zwalnia tak modele starego; wcześniej każdy wczytany model zostawał na karcie przez całe życie biblioteki.
- `GetModelTextureStats()`: tekstury na karcie, których używają wczytane modele, ich bajty, suma ich użyć i bajty, jakie zajęłyby jako kopie. `examples/assets/shared_textures` pokazuje to na trzech skrzynkach; `example_model_loading OUT --assets A --assets B` wypisuje to dla całych folderów wypieczonych otwartych jako jedna biblioteka. Własne liczenie renderera, `FrameStats::texture_bytes`, do 2026-11-03 brało tekstury BC4 (obrazy okluzji) za RGBA8, 8 razy za duże: pamięć karty zmierzona nim wcześniej jest zawyżona tam, gdzie modele mają obrazy okluzji.
- Cooker zapisuje też od nowa `shared_textures/models.txt`, indeks folderu: każdy jego plik modelu z teksturami, które wskazuje, i rozmiarami ich plików (tekst: `model NAZWA LICZBA`, potem wiersze `TEKSTURA BAJTY`). `Open` czyta indeks każdego źródła, żeby `RequestModels` wiedziało, czego model potrzebuje, bez otwierania jego pliku; czytanie zamiast tego pierwszych 4 KB każdego zleconego pliku kosztowało przy 320 obiektach gry 45 ms z plikami w pamięci podręcznej systemu i 1,3 s z zimnego dysku, w głównym wątku, zanim wątki ładowania mogły ruszyć. Tekstury modelu, którego indeks nie wymienia (folder bez indeksu, pliki starszego cookera), znajduje wątek ładowania, który go czyta.
- `ModelLoadProgress::byte_count` liczy własny plik modelu i pliki tekstur, które on wnosi: te, których nie ma na karcie i których nie policzono z modelem zleconym przed nim. Tekstury znalezione przez wątki ładowania (modele spoza indeksu) dochodzą, gdy zostaną znalezione, więc dla nich `byte_count` może rosnąć w trakcie ładowania.
- Zmierzone 2026-11-03 (release, GTX 980) na danych dużej gry. Obiekty, 320 modeli: 487 tekstur, 313 MB na karcie (1366 MB, gdyby każdy model miał własną kopię), pliki 407 MB; `FinishLoading` z plikami w pamięci podręcznej systemu 2,7 s (8,0 s z kopią dla każdego modelu). Rośliny, 690 modeli: 377 tekstur, 371 MB (2161 MB z kopią dla każdego modelu), bez impostorów; pliki 1,1 GB (3,0 GB); 4,7 s. Oba w jednej bibliotece: 803 tekstury, 626 MB (58 MB mniej niż w dwóch bibliotekach), 8,5 s. Gotowanie od zera trwało 74 s i 136 s; gdy nic się nie zmieniło, 0,4 do 5 s.
- `tests/assets/shared_textures_test.cpp` (oba backendy): sześć modeli trzech tekstur gotuje trzy pliki (jeden obraz z jednego pliku, z kopii i ze środka pliku modelu; ten sam obraz jako wycięcie; inny obraz); pliki modeli nie trzymają obrazów; ugotowane drugi raz nic się nie zmienia; zmieniony obraz gotuje od nowa jedyny model, który go używa, a jego stara tekstura znika; zgubiony plik tekstury gotuje od nowa swój model; modele wczytują się z jednym uchwytem na teksturę, a własne liczenie bajtów tekstur renderera równa się teksturom liczonym raz; obrazy są te z plików; zwolnienie zwalnia teksturę dopiero z ostatnim modelem, po zwolnieniu wszystkich nie zostaje żadna tekstura; zwolniony model wczytuje się znów i rysuje jak wcześniej; jeden wątek ładowania i cztery dają te same uchwyty; `LoadModel` przed zleceniem i dla modelu nigdy niezleconego też dzielą; dwa foldery albo folder i archiwum otwarte jako jedna biblioteka dzielą; brak tekstury wywraca jej model z nazwą, a reszta się wczytuje.

### Wczytywanie wielu modeli w tle

```cpp
library.RequestModels({"trees/pine", "trees/oak", "rocks/boulder"});  // uruchamia wątki ładowania
while (!library.GetLoadProgress().IsDone()) {                        // pętla klatek ekranu ładowania
    library.UploadLoadedModels(renderer, 16 * 1024 * 1024);           // najwyżej 16 MB na kartę w tej klatce
    const poligon::ModelLoadProgress progress = library.GetLoadProgress();
    DrawLoadingBar(float(progress.bytes_done) / float(progress.byte_count));
    renderer.BeginFrame(camera, sun, environment); /* ... */ renderer.EndFrame();
}
for (const std::string& failure : library.GetLoadErrors()) { /* "trees/oak: ..." */ }
const poligon::LoadedModel* pine = library.FindModel("trees/pine");
```

- `RequestModels(names)` dodaje modele do kolejki, którą wątki ładowania (`BackgroundWorker`, domyślnie 4, `SetLoadingThreadCount`) czytają i rozpakowują, najwcześniej zlecone najpierw. Poza głównym wątkiem nic z renderera nie jest dotykane.
- `UploadLoadedModels(renderer, max_bytes)`, raz na klatkę w głównym wątku, wysyła przeczytane modele na kartę w kolejności zleceń, dopóki nie przekroczyłby `max_bytes` (poziomy obrazów, wierzchołki, indeksy); pojedynczy model większy od limitu idzie sam. Zwraca wysłane bajty. `FinishLoading(renderer)` robi wszystko naraz (bez paska ładowania); zwraca false, gdy któryś model się nie wczytał.
- `GetLoadProgress()` liczy zlecone modele i rozmiary ich wypieczonych plików (z teksturami, które wnoszą), gotowe i wszystkie; `GetLoadErrors()` wymienia modele, które się nie wczytały, każdy błąd z nazwą modelu. Błąd jednego modelu nie zatrzymuje reszty.
- Model wczytuje się raz, którąkolwiek drogą: `LoadModel` na zleconym modelu czeka na niego (albo sam go czyta, gdy żaden wątek go nie zaczął) i od razu wysyła, przed kolejką; potem `LoadModel` i `FindModel` dają ten sam obiekt. Zlecenie modelu wczytanego wcześniej liczy go jako gotowy.
- Determinizm: uchwyty renderera idą w kolejności zleceń, niezależnie od tego, w jakiej kolejności skończą wątki, a dane są te same (`tests/assets/model_loading_test.cpp`: 1 i 4 wątki, folder i archiwum). Ile modeli wyśle jedno wywołanie, zależy od czasu, więc program, który między wywołaniami `UploadLoadedModels` tworzy inne zasoby renderera (np. strumieniowany teren), może od przebiegu do przebiegu dostać uchwyty w innej kolejności; `FinishLoading` przed taką pracą trzyma je stałe.
- Wątki czytają naprzód, dopóki na kartę nie czeka 512 MB przeczytanych modeli, potem tylko następny w kolejce, żeby długa lista nie leżała w pamięci naraz.
- `AssetLibrary::ReadFile` (a więc czytanie z folderu i z archiwum `POLIPAK1`) jest bezpieczne z kilku wątków naraz: archiwum jest otwierane od nowa przy każdym odczycie. `FindFileOnDisk(name, path, offset, size)` (też z dowolnego wątku) mówi, gdzie leży ugotowany plik: osobny plik albo część archiwum, żeby czytać go kawałkami w trakcie użycia (dźwięk strumieniowany, [audio.md](audio.md)). Reszta `AssetLibrary` jest dla głównego wątku.
- Zmierzone 2026-10-28 (release, GTX 980, dysk SSD SATA) na 73 modelach roślin gry (229 MB, liście 1024 x 1024): `FinishLoading` trwa 0,53 do 0,59 s z plikami w pamięci podręcznej systemu i 0,76 do 0,82 s z zimnego dysku (4 wątki; 1 wątek 1,2 do 1,3 s na zimno, `LoadModel` po kolei 1,6 do 1,8 s na zimno). Wysyłka w głównym wątku to około 0,47 s z tego, mniej więcej 20 ms na 32 MB. `examples/assets/model_loading` mierzy dowolny folder wypieczony: `example_model_loading OUT --assets COOKED [--archive FILE] [--threads N] [--limit MB] [--sequential]` (`--limit 0`: FinishLoading). Liczby z zimnego dysku wzięte po otwarciu każdego pliku raz z `FILE_FLAG_NO_BUFFERING`, co każe Windowsowi wyrzucić jego strony z pamięci podręcznej (bez uprawnień administratora; odczyt archiwum 219 MB wzrósł z 0,10 s do 0,72 s).

## Archiwum zasobów wydania

`tools\package_assets.ps1` robi `poligon-WERSJA-assets.zip` do wydania: zasoby z
`tools\forest_scene\assets.txt` bez tych wymienionych w `-Exclude` (zasobów, których licencja
nie pozwala ich rozdawać; domyślnie `animals/fox`, którego licencja jest niejasna), wypieczone
od nowa z `poligon-assets\source` razem z lądem z `forest.level` i spakowane do
`poligon-assets\cooked\assets.pak`, z `ATTRIBUTION.md` (z `tools\assets\ATTRIBUTION.md`:
autor, tytuł, odnośnik i licencja każdego zasobu) i `README.txt`. Bez `-Zip` kończy na
folderze, żeby listę można było najpierw sprawdzić.

Wydana kopia nie ma źródeł: `forest_scene` i `model_viewer` znajdują `poligon-assets` we
własnym folderze albo w folderze nad nim, widzą, że brak `source`, i otwierają
`cooked\assets.pak` tak, jak jest; `forest_scene` nie wypieka wtedy zasobów ani nie generuje
lądu, a `assets.txt` i `forest.level` czyta obok siebie. `model_viewer` bez argumentów pokazuje
modele, które wymienia `assets.txt` obok niego.

## Rośliny z modeli

`MakePlantKind(model, settings, vegetation)` (`poligon/world/plants.h`) zamienia wczytany model w rodzaj rośliny, kamienia albo martwego drewna i dodaje jego odmiany do `Vegetation`:

- `split_variants`: plik z rzędem różnych roślin daje jedną odmianę na grupę siatek, których pudełka nakładają się widziane z góry (pień i liście jednego drzewa zostają razem); każda jest przesuwana tak, by środek jej podstawy był w początku układu, chyba że `keep_origin`.
- Poziomy: pełny model, każdy prostszy poziom (siatki węzłów nazwanych jak w odmianie), potem impostor, w odległościach `level_distances`; poziom, którego asset nie ma, jest pomijany, a poprzedni sięga jego odległości; bez impostora ostatni poziom z siatką sięga `distance_without_impostor`.
- `wind_bend` i `wind_flutter` trafiają do materiałów (drżenie tylko do wycinanych alfą); `shadow_distance` i `shadow_level_bias` do gatunku.
- `AddPlantCollider(physics, kind, variant, foot, turn, scale)` dodaje to, co zatrzymuje gracza: `PlantCollider::Trunk` (stojący walec o promieniu `trunk_radius`, najwyżej 8 m wysokości), `Block` (pudełko trochę mniejsze niż odmiana) albo nic.

To przeniosło z `forest_scene` grupowanie odmian, szukanie prostszych poziomów i impostorów po folderach oraz wybór kolizji; pętla sadzenia stała się regułami sadzenia (`poligon/world/plant_rules.h`).

To, jaki model jest jako roślina, może stać przy nim w liście assetów, skąd ląd poziomu (niżej) czyta to po nazwie (`LoadPlantSettings`); cooker sprawdza te wiersze i zapisuje je do `NAZWA.pplant` obok modelu, który nie jest z ich powodu wypiekany od nowa, jeśli lista poza tym się nie zmieniła (wersja cooka i format `.pmodel` się nie zmieniły):

```
model trees/pine
source generated/pine/pine.gltf
plant_keep_origin 1               # keep_origin; plant_split 1 = split_variants
plant_distances 28 70 150 1700    # level_distances, każda dalsza od poprzedniej
plant_distance_without_impostor 450
plant_shadow_distance 110
plant_shadow_bias 1
plant_wind 1 1                    # zginanie, drżenie
plant_collider trunk              # none, trunk, block
plant_trunk_radius 0.4
# też: plant_normal_up, plant_casts_ambient_occlusion, plant_occlusion_direct, plant_parameter NAZWA WARTOŚCI
```

## Plik poziomu

```
poligon-level 1

land heights                 # źródło lądu: heights (płaski, plik, maski, woda) albo generator
land.size 1024               # land.NAZWA: ustawienia wysokości (terrain.md, Ląd z wysokości)
terrain.seed 1               # z "land generator" albo bez wiersza "land": TerrainGeneratorSettings po nazwie
terrain.relief 110
render_settings look.txt     # opcjonalnie, względem tego pliku
player_start lake            # albo: player_start X Z OBRÓT (metry na mapie, stopnie)
object rocks/boulder 3538 5112 40 2.2    # asset, x i z na mapie, obrót, skala
world worlds/forest          # opcjonalnie: ląd jest strumieniowany z tego wypieczonego świata
world.patch_size 512
world.background_spacing 64
world.origin -512 0 -512     # opcjonalnie: gdzie w świecie jest pierwszy róg mapy
water.wave_strength 0.15    # opcjonalnie: wygląd jezior, WaterMaterial po nazwie

ground ground/forest_floor   # warstwa podłoża: jej tekstury NAZWA_color i NAZWA_normal
tile 3                       # co ile metrów się powtarzają
strength 0.35
moisture 0 0.45 0.15         # warunki na mapach, jak w regułach sadzenia
patch 45 0.45
```

- `LoadLevel`, `ParseLevel`, `SaveLevel` (`poligon/world/level.h`). Nieznane słowa i złe wartości to błędy z numerem wiersza; wiersze, których pierwsze słowo bierze inny czytelnik (np. reguły sadzenia), trafiają do `Level::other_lines`. `LoadLevel` zapamiętuje folder pliku (`Level::folder`, nie jest zapisywany), względem którego są pliki lądu (`Level::GetPath`).
- `land heights` albo `land generator` mówi, skąd pochodzi ląd (`Level::land_source`); poziom bez tego wiersza, jak każdy sprzed 2026-12-03, ma ląd generatora i czyta się i zapisuje jak dotąd. Wiersze `land.NAZWA` ustawiają `LevelLandHeights` (`SetLevelLandSetting`, `GetLevelLandSettings`); `WriteLevel` zapisuje je dla lądu z wysokości, a wiersze `terrain.` dla generowanego.
- `player_start lake` używa `FindLakeViewpoint` (`poligon/world/terrain_generator.h`): łagodny teren 150 do 500 m od największego jeziora, jak najwyżej nad nim, z jego środkiem w widoku.
- `SetTerrainGeneratorSetting` / `GetTerrainGeneratorSettings` czytają i zapisują ustawienia generatora po nazwie; `terrain_tool generate` używa tych samych nazw.
- Warstwy podłoża (`ParseGroundLayers`, `poligon/world/terrain.h`) to bloki jak reguły sadzenia, najwyżej osiem, numerowane w kolejności pliku; oba czytniki omijają swoje bloki nawzajem. Wybierają, gdzie każda tekstura podłoża pokrywa ląd (`TerrainLayerRule`); strumieniowany świat wypieka ich wagi w swoje łaty.
- `forest_scene` czyta `tools/forest_scene/forest.level`: domyślny teren, start nad jeziorem, trzy głazy postawione ręcznie, 7 warstw podłoża, 18 reguł sadzenia i strumieniowany świat, w który jest wypiekany (`worlds/forest`).

## Ląd poziomu

`LevelLand` (`poligon/world/level_land.h`) składa wszystko, co wiersze poziomu mówią o jego lądzie, i to strumieniuje: teren z warstwami podłoża i kolorem lądu (terrain.md, Kolor lądu), jeziora, rośliny, pokrycie ziemi, zasłonięcie nieba przez wzgórza i korony, ciała. Nie potrzebuje sceny ani flecs; używają go `Application` ([scene.md](scene.md)) i edytor ([editor.md](editor.md)). Przykład: `examples/scene/scene_land`. Test: `tests/world/level_land_test.cpp`.

```cpp
poligon::LevelLand land;
poligon::LevelLandSettings settings;
settings.folder = "data/land";             // wypiekany tam, gdy go nie ma albo jest nieaktualny
land.Open({&renderer, &assets, &physics}, level, settings, error);
land.RequirePatches(positions);            // przed każdym tickiem: ciała, tylko według położeń
land.Update(camera.position, quality);     // co klatkę przed BeginFrame
land.Draw(camera);                         // między BeginFrame a EndFrame
```

- Poziom ma ląd, gdy podaje świat (`world NAZWA`). Mapa leży w świecie od `world.origin X Y Z` (`Level::world_origin`, 0 0 0, gdy brak; połowa rozmiaru poniżej zera daje środek w 0 0): pozycja w świecie minus to miejsce to pozycja na mapie. Inne położenie nie wymaga wypieku. Start gracza i rzeczy postawione ręcznie są w świecie; pociągnięcia pędzla, reguły roślin i warunki na mapie.
- `LevelLandSettings::folder`: wypieczony świat; wygenerowany ląd leży obok, w `FOLDER_cache`. Pusty: świat jest czytany z assetów tak, jak jest (wydana gra). Gdy brak go albo jest nieaktualny, wypieka go tam tylko `LevelLandSettings::cooker` (`&CookLevelLand`, strona narzędzi: edytor, przykłady, narzędzia); bez niego albo z `cook` równym false brak albo nieaktualność świata to błąd mówiący, jak go wypiec (edytor, `poligon release`, `asset_cooker --level`). `CookLevelLand`, `GenerateLevelTerrain` (część powolna; dla lądu z wysokości nic) i `IsLevelLandCooked` robią to osobno; działają na dowolnym wątku.
- `CheckLevelLand` mówi, co jest nie tak z ustawieniami, z których nie da się zrobić lądu (rozmiary i odstępy, które do siebie nie pasują); samo `GenerateTerrain` i łaty kończą wtedy program, więc wszystko tutaj najpierw to sprawdza.
- Rodzaje roślin: model ze swoimi wierszami `plant_` albo zrobiony przez silnik (`procedural/reed`, `cattail`, `water_lily`, `short_grass`, `meadow_grass`, `flowers`). Brakujący model albo tekstura są pomijane i wymienione w `GetWarnings`; bez tekstur podłoża ląd jest gołą ziemią.
- `RebuildPlants(level, error)` przyjmuje nowe reguły: rośliny, pokrycie, korony i ciała roślin powstają od nowa (mają własny streamer), ląd zostaje. `ReadLevelLand` i `WriteLevelLand` czytają i zapisują reguły i warstwy wśród wierszy poziomu; reguła zachowuje swoje ziarno, więc usunięcie jednej nie przesuwa roślin innych.
- Dwa streamery to dwa wątki wczytujące. Bez renderera są tylko wysokości i ciała lądu.
- **Pociągnięcia** (`poligon/world/land_strokes.h`): to, co namalowano na lądzie pędzlami, w osobnym pliku tekstowym obok poziomu (`strokes NAZWA.strokes` w poziomie): `raise`, `flatten`, `smooth`, `ground` (warstwa), `clear` (bez roślin i pokrycia), `plant` (rodzaj). Pociągnięcie z `amounts` (sekundy trzymania w każdym punkcie; `strength` to wtedy metry na sekundę albo tempo) jest od pędzla działającego w czasie trzymania; bez nich działa raz wzdłuż linii. Są nakładane na wypieczone łaty przy ich czytaniu (`LandWithStrokes`), więc nic nie jest wypiekane znów, a liczone są tylko dotknięte łaty; sąsiednie łaty schodzą się co do bitu i te same pociągnięcia zawsze dają ten sam ląd, razem z bryłami. `LevelLandSettings::strokes` (plik poziomu przez `LoadLandStrokes`; robi to `Application`), `LevelLand::SetStrokes` w trakcie. Dalekie tło ma pociągnięcia z chwili otwarcia; woda, wilgoć, spływ, osad i skała zostają z generatora (podniesione miejsce w jeziorze staje się wyspą, wykopane obok zostaje suche); malować można najwyżej 8 warstw podłoża; malowane rośliny to rodzaje roślin, nie pokrycie. Test: `land_strokes_test`.
- `GenerateTerrain` da się przerwać z innego wątku; `GetLevelLandCacheSize` i `ClearLevelLandCache` dbają o wygenerowane lądy trzymane obok folderu.
- Sprawdzone: `forest.level` otwarty w edytorze ma wokół startu 54 łaty, 10 powierzchni jezior i 73254 rośliny; `forest_scene` ma 54, 10 i 72932 (we własnym kodzie trzyma wolną polanę w stronę jeziora).

Czego tu nie ma: dalekiego lasu (`FarForest`), mapy zdeptania, śladów i polan (`forest_scene` ma swoje); gra dodaje je przez `GetTerrain`, `GetLandSource` i pozostałe.

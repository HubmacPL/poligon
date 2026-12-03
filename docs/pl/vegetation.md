# Roślinność

Rysowanie roślin, kamieni i innych rzeczy, które stoją w wielkich ilościach: instancjonowanie, poziomy szczegółowości, komórki.

Nagłówki: `poligon/world/vegetation.h`, `poligon/world/ground_cover.h`, `poligon/world/plant_rules.h`, `poligon/world/procedural_plants.h`, `poligon/world/trample.h`, `poligon/render/renderer.h` (`DrawMeshInstances`, `BakeImpostor`, `DrawImpostorInstances`, `SetTrampleMap`), `poligon/render/impostor.h`. Narzędzie: `impostor_baker`. Przykłady: `examples/world/vegetation`, `examples/render/impostor`. Testy: `tests/world/vegetation_render_test.cpp`, `tests/render/impostor_render_test.cpp`, `tests/render/instance_brightness_test.cpp`, część o instancjonowaniu w `tests/render/scene_render_test.cpp`.

**Stan:** instancjonowanie, poziomy szczegółowości wybierane według odległości, komórki, osobne traktowanie cieni, impostory jako najdalszy poziom, płynne przejścia między poziomami, narzędzia do prostszych poziomów drzew i do impostorów, wiatr, rośliny sadzone regułami czytającymi mapy terenu, runo tworzone w locie wokół kamery, trawa i kwiaty z kodu, wydeptane ścieżki, dalekie lasy jako pasy.

## Pojęcia

- **Instancjonowanie**: jedna siatka rysowana wiele razy jednym poleceniem rysowania, każda kopia z własnym przekształceniem. Las tysiąca sosen jednego rodzaju kosztuje garść poleceń, a nie tysiące.
- **Poziom szczegółowości** (LOD): ta sama roślina jako kilka siatek, od pełnej z bliska po proste z daleka.
- **Komórka**: kwadratowy kawałek świata (domyślnie 32 m), który trzyma swoje rośliny. Całe komórki można pominąć albo przekazać bez patrzenia na pojedyncze rośliny.
- **Kartka liści**: mały płaski kawałek ze zdjęciem gałązki, wycinany przezroczystością. Korony drzew składają się z tysięcy takich kartek.
- **Impostor**: zastępca modelu widzianego z daleka: jedna płaska karta zawsze zwrócona do kamery, pokazująca zdjęcia modelu zrobione wcześniej z wielu kierunków.
- **Przenikanie kropkowane** (dithered fade): dwa poziomy rośliny rysowane naraz, każdy zostawia piksele, które drugi pomija, według stałego wzoru, więc jeden rozpływa się w drugim zamiast przeskakiwać.

## Instancjonowanie w rendererze

- `Renderer::DrawMeshInstances(mesh, material, transforms, count, options)` rysuje `count` kopii. Przekształcenia są kopiowane w chwili wywołania.
- Każda kopia jest odrzucana osobno, względem widoku kamery i względem każdej kaskady cieni (kulą wokół siatki).
- `InstanceOptions::draw_in_view = false` sprawia, że kopie tylko rzucają cienie; `shadow_cascades` to maska bitowa kaskad, do których są rysowane (0 = bez cienia). W ten sposób cienie dostają prostsze siatki niż obraz.
- `ComputeShadowCascadeEnds(near_plane, shadow_distance)` mówi, gdzie kończy się każda kaskada.
- **Jasność na kopię:** `SetInstanceBrightness(transform, b)` sprawia, że kolor kopii to `b` razy kolor materiału (1 = bez zmian), na obrazie i w impostorach; `GetInstanceBrightness` ją odczytuje. Jest zapisana w `transform[0][3]`, które zwykła macierz zostawia na 0, jako `b - 1`, więc zwykłe macierze znaczą 1; culling i shadery czytają tylko trzy pierwsze wiersze macierzy. `Vegetation::AddInstance(species, transform, brightness = 1)` przyjmuje ją dla każdej rośliny (części rośliny zachowują ją przez własne macierze), `PlacedPlant::brightness` dla każdej rośliny strumieniowanego świata. Jedna liczba na kopię zamiast koloru wierzchołków (`COLOR_0`), który wymagałby koloru w każdym wierzchołku każdej siatki. Test: `tests/render/instance_brightness_test.cpp` (sześciany przy 0,5 i 1, rysowane wprost i posadzone z częścią przesuniętą od stopy, wychodzą w połowie i w pełni jasne).
- `FrameStats` liczy `instances_submitted`, `instances_drawn`, `shadow_instances` i `instance_draw_calls`.
- Pod spodem: przekształcenia, które przeszły odrzucanie, trafiają ze wszystkich partii do jednego bufora wysyłanego raz na klatkę; `mesh_instanced.vert.hlsl` czyta przekształcenie po numerze instancji. Nie dla siatek ze skinningiem.

## System roślinności

```cpp
poligon::VegetationSpecies pine;
pine.levels = {{full_parts, 28.0f}, {medium_parts, 70.0f}, {low_parts, 450.0f}};  // części, używane do tej odległości
pine.shadow_distance = 90.0f;   // dalej bez cienia
pine.shadow_level_bias = 1;     // cienie używają poziomu o jeden prostszego niż obraz

poligon::Vegetation vegetation;                       // komórki 32 m
const int species = vegetation.AddSpecies(pine);
vegetation.AddInstance(species, transform);           // raz na roślinę
// co klatkę, między BeginFrame a EndFrame:
vegetation.Draw(renderer, camera);
```

- **Gatunek** to lista poziomów, od najbliższego. Każdy poziom ma części (siatka, materiał, przekształcenie względem stopy rośliny) i odległość, do której jest używany. Za ostatnim poziomem roślina nie jest rysowana.
- Odległości mierzy się po ziemi od kamery.
- `Draw` przechodzi komórki w stałej kolejności. Komórka, w której nic nie jest w zasięgu, jest pomijana; komórka poza widokiem kamery (jej pudełko powiększone o 30 m na wysokość roślin) przekazuje rośliny tylko jako rzucające cień; komórka leżąca w całości w jednym poziomie jest przekazywana w jednym kawałku; tylko komórki na granicy poziomów są przeglądane roślina po roślinie. Potem każdy gatunek i poziom staje się jednym wywołaniem `DrawMeshInstances` na część dla obrazu, plus wywołania tylko dla cieni (`draw_in_view = false`) dla roślin w zasięgu cieni, rysowanych poziomem cienia.
- `SetDistanceScale(detail, shadow)` mnoży wszystkie odległości poziomów i odległości cieni, do strojenia suwakami.
- `GetStats()`: rośliny na poziom, pominięte komórki, partie.
- Siatki i tekstury należą do wywołującego; system trzyma tylko uchwyty i przekształcenia.
- `VegetationSpecies::fade_width` (domyślnie 0,1): część odległości każdego poziomu, na której roślina przechodzi w następny poziom, a za ostatnim w nic. Roślina w 66 m poziomu kończącego się na 70 m jest rysowana na obu poziomach. Przenikanie jedzie w ostatniej wartości macierzy każdej instancji (`[3][3]`, 1 w zwykłym przekształceniu): między 0 a 1 zostaje taka część pikseli kopii, między -1 a 0 taka część jest pomijana. Każdy shader wierzchołków przekazuje ją dalej, a shadery pikseli przebiegu sceny, cieni i głębi ją stosują (`KeptByFade` w `common.hlsli`), więc cienie i mgła idą za nią. Bez czasowego wygładzania krawędzi wzór może być widoczny jako drobne ziarno na nielicznych roślinach w trakcie przejścia.
- Poziom z ustawionym `impostor` jest rysowany jako ten impostor zamiast swoich części (`DrawImpostorInstances`). Impostory nie rzucają cieni; jeśli poziomem cienia byłby impostor, cień rzuca ostatni poziom z siatkami.
- Cień rośliny też nie urywa się na `shadow_distance` w jednym kroku: na ostatniej części `fade_width` tej odległości rozpływa się tym samym wzorem. Rzucające cień powinny sięgać dalej niż pokazywane cienie (`forest_scene`: 110 m dla drzew przy zasięgu cieni 65 m), bo drzewo za zasięgiem cieni nadal rzuca cień do środka; inaczej cienie pojawiają się dopiero, gdy ich drzewo wejdzie w zasięg.

## Części mieszane

Roślina może mieć część przezroczystą (`VegetationPart::material.blend = BlendMode::Blend`: okno chaty, woda na skale). Takiej części nie da się instancjonować, bo powierzchnie mieszane trzeba sortować po jednej, więc system dzieli roślinę:

- Części pełne zostają instancjonowane. Część mieszana każdej rośliny w widocznej komórce i w zasięgu swojego poziomu idzie przez `Renderer::DrawMesh` do sortowanej kolejki przebiegu mieszania. `VegetationStats::blended_parts` je liczy.
- **Zanikanie między poziomami:** część mieszana nie rozpuszcza się ditheringiem, bo byłoby to widać przez przezroczystą powierzchnię. Jej alfa spada wraz z zanikaniem: tam, gdzie część pełna byłaby rozpuszczona w połowie, szyba ma połowę alfy. Jeśli następny poziom ma tę samą część, wchodzi ona alfą w tym samym czasie; jeśli nie, zanika.
- **Impostory:** `Renderer::BakeImpostor` pomija części mieszane na obrazach, bo szyba upieczona jako pełna byłaby ścianą, a wycięcie 0,5 zamieniłoby szkło w nic albo w pełną taflę zależnie od jego alfy. Dalej liczą się do rozmiaru karty. W impostorze okno jest więc dziurą, przez którą widać to, co pokazują części pełne za nim; modelu z samych części mieszanych nie da się upiec (błąd krytyczny). Części prostszego poziomu siatki dopasowują się jak zawsze po nazwie materiału, więc poziom, którego plik nie ma szyby, jest bez szyby.
- **Cienie:** części mieszane ich nie rzucają i nie ma ich w partiach cieni, także dla rośliny w `shadow_only`.
- **Jasność i wiatr:** jasność z `AddInstance` mnoży kolor części; wiatr działa jak na każdej siatce, z odpowiedzią materiału.
- **Pokrywa ziemi** odrzuca materiał mieszany błędem krytycznym w `GroundCover::AddLayer`: kępy idą w dziesiątki tysięcy, a każda kosztowałaby wywołanie rysowania.
- **Druga droga** to instancjonowanie części mieszanych jednego gatunku w jednym wywołaniu, sortowanych co klatkę na procesorze; rozbiłaby kolejność względem innych obiektów mieszanych, chyba że sortować je razem. Niezbudowane i niezmierzone: przy 1000 szyb droga powyżej kosztuje 0,5 ms procesora.

Koszt w scenie `examples/world/blended_plants` (1920 x 1080, GTX 980, 300 klatek, szyby szerokie na około 30 pikseli, dwa przebiegi, pamięć karty najwyżej 1,5 GB z 4): klatka 1,5 ms przy 1 szybie, 1,6 ms przy 100, 1,75 ms przy 1000; `FrameStats::cpu_milliseconds` (`EndFrame`, z sortowaniem i zapisem poleceń) 0,17, 0,25, 0,74 ms. Każdy pokryty piksel kosztuje jak każda oświetlana powierzchnia, więc duże szyby kosztują więcej.

## Pokrywa ziemi

Trawa, paprocie, pokrzywy, ściółka, drobne rośliny i kamyki: za dużo, żeby je przechowywać dla mapy, więc powstają w locie wokół kamery (`poligon/world/ground_cover.h`). Przykład: `examples/world/ground_cover`; test: `tests/world/ground_cover_test.cpp`.

```cpp
poligon::GroundCoverLayer grass;
grass.species = grass_species;          // części na poziom, jak w Vegetation; ostatnia odległość poniżej promienia
grass.density = 1.2f;                   // na metr kwadratowy tam, gdzie wolno w pełni
grass.max_slope_degrees = 40.0f;
grass.patch_threshold = 0.3f;           // rośnie miękkimi plamami; 0 = równo wszędzie
grass.align_to_ground = true;           // pochyla się ze zboczem
poligon::GroundCover cover(terrain, 90.0f);   // rośliny istnieją w promieniu 90 m od kamery, w komórkach 16 m
cover.AddLayer(grass);
// co klatkę:
cover.Update(camera.position);          // buduje komórki, które weszły w zasięg, porzuca te, które wyszły
cover.Draw(renderer, camera);           // między BeginFrame a EndFrame
```

- Rośliny komórki wynikają z reguł (nachylenie, zakres wysokości, szum plam) i skrótu położenia komórki oraz ziarna warstwy, więc ta sama komórka zawsze ma te same rośliny, niezależnie od kolejności budowania. Wszystkie liczby losowe rośliny są losowane przed regułami, więc roślina odrzucona przez regułę nie przesuwa następnych.
- `Update` nic nie robi, dopóki kamera zostaje w jednej komórce; przejście do nowej buduje komórki, które weszły w zasięg (kilka, każda w ułamku milisekundy), i przekazuje wszystkie żywe rośliny do `Vegetation` w środku, które rysuje je z poziomami, przenikaniem, wiatrem i cieniami jak wszystko inne.
- `sink_meters` zakopuje kamyki odrobinę; `scale_min`/`scale_max` różnicują wielkość; `brightness_min`/`brightness_max` różnicują jasność każdej rośliny (trawa gry: 200 do 255 z 255 na kępę), wybraną z hasha jej położenia w milimetrach, więc przebudowana komórka daje każdej roślinie tę samą wartość i żadna roślina się nie przesuwa (liczby losowe rozstawiania zostają nietknięte; sprawdza to `tests/world/ground_cover_test.cpp`); `CollectInstances` wylicza, co istnieje (testy, narzędzia). `GetDensity(layer, x, z)` podaje, ile roślin na metr kwadratowy warstwa średnio wyrasta w danym miejscu (jej gęstość tam, gdzie pozwalają kępy, nachylenie, wysokość i warunki map), bez skali gęstości z jakości grafiki, żeby to, co gra z niej wnioskuje (goła ziemia dla tropów, pokarm dla zwierzęcia), nie zmieniało się z ustawieniami grafiki; rozstawianie i ona dzielą funkcję kęp.
- W `forest_scene`: trawa (3 na m², plamami, co trzeci z 21 wariantów kępek, cienie tylko do 8 m), paprocie, pokrzywy, niskie krzewy i małe omszałe kamienie rosną w promieniu 90 m od gracza na całych 6 × 6 km, po jednej warstwie na wariant modelu; nic z tego nie jest już sadzone. Drzewa, duże krzewy, głazy, pniaki i pnie zostają posadzone (`Vegetation`), bo mają kolizje i cienie z daleka. Zmierzone (release, bez okna, 200 klatek, ten sam bieg z promieniem skróconym do 1 m jako odniesienie): 1,1 do 1,6 ms na klatkę za około 16000 dodatkowych instancji w zasięgu, z czego 4000 do 4500 w kadrze. Każda warstwa kosztuje jedno polecenie rysowania na przebieg, więc rodzaj z wieloma wariantami powinien używać kilku z nich albo mieć warianty połączone w kępy.
- Warstwy mogą iść za mapami generatora terenu (patrz Reguły sadzenia niżej), a rośliny na wydeptanym terenie się kładą (patrz Wydeptane ścieżki). Jeszcze nie: płynne pojawianie się, gdy komórka powstaje bliżej niż najdalsza odległość warstwy.

## Reguły sadzenia

Nagłówek: `poligon/world/plant_rules.h`. Przykład: `examples/world/plant_rules`. Test: `tests/world/plant_rules_test.cpp`.

- To, gdzie rosną rośliny, to dane: reguły w pliku poziomu (`poligon/world/level.h`), które czytają mapy generatora terenu. Reguła nazywa rodzaj i podaje gęstość (roślin na metr kwadratowy tam, gdzie każdy warunek jest w pełni spełniony), odstęp, zakres rozmiarów, warunki na lądzie (`slope`, `height`, `moisture`, `sediment`, `rock`, `flow`, `water_distance`, `water_depth`, każdy jako dół, góra i zanik, oraz `map NAZWA dół góra zanik` na nazwanej mapie lądu, np. `forest` z importu; patrz `MapConditions`), kępy (`patch ROZMIAR POKRYCIE`), obszar wokół startu gracza, `sink`, `align`, `on_water` i `seed`. `ParsePlantRules` czyta je z wierszy, które `LoadLevel` zostawia innym czytelnikom (podaj `GetPlantRuleWords()`); złe wiersze to błędy z numerem wiersza.
- Reguły `plant` stawiają rzeczy raz, na obszarze (`PlacePlants`): roztrzęsiona siatka o danym odstępie, jeden kandydat na komórkę, zostawiany z prawdopodobieństwem gęstość × odstęp do kwadratu × waga warunków × kępy. Każda komórka decyduje ze swoich współrzędnych i ziarna, więc rozstawienie nie zależy od kolejności czegokolwiek. Reguły jednej grupy (`group`) dzielą siatkę (`PlacePlantGroup`): w każdej komórce rośnie najwyżej jedna z nich, wybrana z prawdopodobieństwami, jakie miałaby każda osobno, więc drzewa różnych rodzajów nigdy w siebie nie wchodzą.
- Reguły `cover` stają się warstwami pokrywy ziemi: `GroundCoverLayer::conditions` bierze warunki reguły, a `GroundCover::SetMaps(maps, world_to_map)` daje warstwom mapy; roślina zostaje wtedy z prawdopodobieństwem wagi warunków (dodatkowa liczba losowa jest losowana tylko przy ustawionych mapach, więc pokrywa bez map rozstawia się dokładnie jak dotąd).
- W `forest_scene` (`tools/forest_scene/forest.level`): sosny na suchym, świerki i brzozy tam, gdzie wilgotniej, dęby na łagodnych zboczach, w jednej grupie na siatce 9 m do 1200 m, żadne na ścianach wąwozów, w wodzie ani przy brzegu; młode drzewa, krzewy, głazy, pniaki i zwalone pnie w promieniu 250 m; trzcina, pałka i grzybienie przy każdym jeziorze w promieniu 1500 m; trawa, paprocie, pokrzywy, niskie krzewy i drobne kamienie jako pokrywa. Około 71000 rzeczy staje w niecałą sekundę. Polana w stronę jeziora to własny filtr sceny (argument `keep`), nie reguła.

## Rośliny wodne i przybrzeżne

Nagłówek: `poligon/world/procedural_plants.h`. Nie znaleziono darmowych (CC0) modeli trzciny, pałki ani grzybieni, więc robi je silnik: `MakeReedModel`, `MakeCattailModel`, `MakeWaterLilyModel` zwracają model z trzema różnymi kępami obok siebie i ich własnymi małymi teksturami (też robionymi kodem), które `MakePlantKind` z `split_variants` zamienia w trzy odmiany; `UploadLoadedModel` kładzie taki model na kartę graficzną tak, jak zrobiłaby to biblioteka assetów.

- Trzcina: 18 do 31 łodyg w kępie, po 2 lub 3 taśmowate liście, 1,6 do 2,6 m, wygięte na zewnątrz, i pierzasta brązowa wiecha na mniej więcej połowie łodyg (skrzyżowane karty). Pałka: sztywniejsze, szersze liście i 3 do 6 łodyg z brązową kolbą. Grzybienie: 6 do 13 okrągłych liści z wcięciem, leżących na wodzie, i do 2 białych kwiatów.
- Reguły stawiają je według głębokości wody i odległości od brzegu: trzcinę w wodzie do pół metra i na linii brzegu, pałkę między 8 a 40 cm, grzybienie pływające (`on_water 1`) od 0,7 do 2,5 m. Na jeziorze lądu z wysokości głębokość to głębokość jego dna: na płyciźnie dna natural ([terrain.md](terrain.md), Dna) rośnie trzcina i pałka, misa zostawia im wąski pierścień. Rzeki dają głębokość i odległość od wody jak jeziora.
- Ograniczenia: liście to proste paski, a wiechy karty; bez prostszych poziomów (są małe i rysowane do 45 m); grzybień nie kołysze się na falach.

## Trawa i kwiaty robione kodem

- `MakeGrassModel(seed, tufts, height_min, height_max, blades_min, blades_max)` (`poligon/world/procedural_plants.h`) robi kępy prawdziwych źdźbeł: wąskie paski z trzech kawałków zwężające się w szpic, odchylone i wygięte na zewnątrz, w ośmiu trochę różnych zieleniach z suchymi końcami (obraz 64 × 128 robiony kodem). Około 65 trójkątów na kępę. W odróżnieniu od obrazków trawy na kartach wyglądają dobrze z każdej strony i z góry, gną się źdźbło po źdźble na wietrze i kładą na wydeptanym terenie.
- `MakeFlowerModel(seed)`: trzy kępy cienkich łodyg z dwoma liśćmi i pięciopłatkowym kwiatem, białym, żółtym i fioletowym.
- Ich materiały ustawiają dwa pola `Material` zrobione dla trawy (zob. rendering.md): `back_faces_keep_normal`, bo normalne źdźbeł wskazują głównie w górę, żeby trawa była oświetlona jak ziemia, z której rośnie, oraz `casts_ambient_occlusion = false`, bo przyciemnianie zagłębień w przestrzeni ekranu bierze cienkie źdźbło za litą ścianę i czerniło źdźbła oraz ziemię wokół każdej kępy.
- W `forest_scene` są pokrywą ziemi: krótka trawa (0,12 do 0,3 m, 8 kęp na metr kwadratowy, rysowana do 30 m) na większości otwartego terenu, trawa łąkowa (0,4 do 0,8 m) i kwiaty w wilgotniejszych plamach, a pobrane kępy w mniejszej gęstości dla rozmaitości. Koszt: w granicach szumu pomiaru w każdym presecie.
- Ograniczenia: źdźbła to płaskie paski bez mapy normalnych; bez prostszych poziomów (kończą się na 30 do 45 m, gdzie przejmuje tekstura podłoża); trawnik gęsty jak prawdziwy wymagałby dużo więcej źdźbeł albo obrazków trawy na kartach.
- Pobrane kępy trawy (Poly Haven `grass_medium_01` i `grass_medium_02`, CC0) dodają grubsze kępy: ich maski alfa połączono z obrazem koloru przez `image_tool merge-alpha`, a prostsze poziomy zrobiono przez `simplify_model.py ... foliage` (0,4 i 0,15). W `forest_scene` to `plants/grass_medium` (zielona, 2 na metr kwadratowy, co druga odmiana) i `plants/grass_tall` (jasna i sucha, na suchszym terenie), z poziomami do 6, 15 i 35 m. Koszt: około 0,5 do 1 ms w medium i high.
- `PlantSettings::normal_up` i `casts_ambient_occlusion` przekazują oba ustawienia oświetlenia wszystkim materiałom rodzaju (zob. `Material` w rendering.md). Pobrana trawa potrzebuje `normal_up = 1`: jej normalne biegną wzdłuż każdej karty i tak oświetlone kępy wychodziły czarne. Paprocie, pokrzywy i niskie krzewy mają 0,5. Wszystkie niskie rośliny są wyłączone z przyciemniania zagłębień.
- `PlantSettings::occlusion_direct` (0 do 1) trafia do każdego materiału rodzaju, gdy jest większe od jego własnego: jaka część mapy zacienienia modelu ściemnia też słońce i inne światło bezpośrednie (`Material::occlusion_direct`, rendering.md). 1 dla liści, których mapa ma trzymać wnętrze korony w ciemności także w słońcu, jak w grach mnożących kolor liścia przez mapę. Poziom impostora bierze największą wartość z materiałów (`VegetationLevel::occlusion_direct`); impostor stosuje ją do wypalonego w nim zacienienia przy rysowaniu.

## Wydeptane ścieżki

Nagłówek: `poligon/world/trample.h`. Test: część o wygniataniu w `tests/world/vegetation_render_test.cpp` i w `tests/world/plant_rules_test.cpp`.

- `TrampleMap` to kwadratowa siatka (domyślnie 128 m, 256 komórek) wartości od 0 (nietknięte) do 1 (płasko) wokół gracza. Gra przygniata rośliny tam, gdzie coś chodzi (`Trample(position, radius, amount)`), pozwala im powoli się podnosić (`Recover`) i przesuwa siatkę za graczem o całe komórki (`Recenter`), więc wartości zostają na swoim miejscu na terenie. To zwykła arytmetyka na tickach gry, więc powtórki zostawiają te same ścieżki. Zapis gry trzyma je przez `SaveState` i `LoadState` ([save_games.md](save_games.md)).
- `Renderer::SetTrampleMap(&map)` kopiuje ją na kartę, gdy się zmieniła; shader wierzchołków instancji czyta ją przy podstawie każdej rośliny, a roślina, której materiał gnie się na wietrze (`wind_bend` powyżej 0), przechyla się w swoją stronę i obniża, do 15% wysokości, w każdym przebiegu (jej cień idzie za nią).
- W `forest_scene`: chodzenie kładzie trawę w około pół sekundy, biegające lisy robią to samo na swoich okręgach, a rośliny podnoszą się w około półtorej minuty; chodzenie tą samą drogą utrzymuje ścieżkę.

## Impostory

Poziom gatunku rysowany shaderem materiału ze ścieżką impostora jest wypiekany `Vertex` i `Surface` tego shadera, a jego impostor rysowany z `Light` shadera (`VegetationLevel::impostor_material`, `DrawImpostorInstances` z `Material`; [shaders.md](shaders.md)). Rośliny z modeli biorą pierwszy materiał, którego shader ma ścieżkę impostora. Shader z `MATERIAL_HAS_CUSTOM` zachowuje własne wartości na impostorze w trzecim obrazie, a `PlantSettings::shader_parameters` rodzaju trafiają do jego materiałów ([shaders.md](shaders.md), Wartości w czasie gry, Impostory).

```cpp
poligon::Impostor pictures;
renderer.BakeImpostor(parts, part_count, 8, 128, pictures);   // 8 x 8 kierunków, po 128 px
poligon::SaveImpostor("pine.impostor", pictures);           // albo LoadImpostor
const poligon::ImpostorHandle pine_card = renderer.CreateImpostor(pictures);
pine.levels.push_back({{}, 1700.0f});                       // poziom rysowany do 1700 m ...
pine.levels.back().impostor = pine_card;                    // ... jako impostor
```

- `BakeImpostor` fotografuje model naszym własnym rendererem, bez perspektywy, z 8 × 8 kierunków rozłożonych po półkuli nad nim (układ „półoktaedryczny”: środek siatki patrzy prosto w dół, jej brzeg od horyzontu). Każde zdjęcie zawiera to, czym jest powierzchnia, a nie jak jest oświetlona: kolor z pokryciem i kierunek, w który zwrócony jest każdy piksel, z zacienieniem otoczenia materiału w kanale alfa (rozlanym poza obrys jak kolory, żeby mipmapy nie przyciemniały krawędzi). W grze impostor jest oświetlany przez `lighting.hlsli` jak wszystko inne, więc idzie za słońcem, niebem i mgłą.
- Rysowanie: jedna karta na instancję, wielkości modelu, zwrócona do kamery. Dla każdego piksela czytane są cztery klatki najbliższe kierunkowi patrzenia (każda w punkcie, w którym piksel karty pada na płaszczyznę zdjęcia tej klatki) i mieszane według tego, jak blisko jest każdy kierunek. Z boku i ze wzgórza obraz zmienia się płynnie, gdy kamera się porusza.
- Instancja może być obrócona wokół pionu i równo przeskalowana; wypalone normalne obracają się razem z nią.
- Pliki: `NAZWA.impostor` (klatki, środek, promień jako tekst), `NAZWA_color.png`, `NAZWA_normal.png` (`poligon/render/impostor.h`). Pliki w wersji 2 trzymają zacienienie w alfie obrazu normalnych; pliki w wersji 1 (wypalone wcześniej) wczytują się bez zacienienia, a wypieczone modele w formacie 2 podają `CreateImpostor` wartość `normal_alpha_is_occlusion = false`.
- `impostor_baker MODEL WYJŚCIE.impostor [--frames N] [--size PIKSELE] [--keep-origin]` wypala jeden plik modelu. Stopa modelu trafia do początku układu, tak jak w `forest_scene`; `--keep-origin` zostawia ją w bok tam, gdzie ma ją plik (generowane drzewa mają tam pień).
- Jeden impostor z 8 × 8 klatek po 128 px to dwa obrazy 1024 × 1024, 11 MB na karcie graficznej z mipmapami; kompresja tekstur zmniejszy to później.
- Ograniczenia: karta jest płaska, więc jej obrys nie zmienia się, gdy kamera przesunie się tylko trochę bliżej albo w bok, i nie zasłania ziemi za sobą tak jak pełna korona; przeznaczona na 100 m i dalej. Kula modelu jest pokazana w pełnym rozmiarze w każdej klatce, więc wysokie, smukłe drzewo wypełnia tylko część klatki.

## Daleki las

Rośliny stoją tylko na łatach swojego okna (7 x 7 w `forest_scene`); dalej ląd byłby goły. `FarForest` (`poligon/world/far_forest.h`) rysuje tam lasy jako pionowe pasy namalowanych drzew, „płetwy” z theHunter Classic: pasy stoją wzdłuż linii co `strip_spacing` metrów (64 m) w obu kierunkach, mają `strip_height` metrów wysokości, stoją na wysokościach `LandInfo::background` i są zagłębione w nie o `sink` metrów, a każdy pokazuje `strip_texture` (drzewa stojące na dolnej krawędzi, przezroczyste nad nimi, powtarzane co `texture_length` metrów wzdłuż pasa). Mapa gęstości nad lądem (`density`, `HeightMap` z wartościami od 0 do 1 we współrzędnych tła) mówi, gdzie: pokrycie pasa to alfa obrazu razy gęstość, a kawałek bez gęstości na obu końcach jest pomijany. Z daleka, na stokach i na tle nieba, dają obrys i kolor lasu.

```cpp
poligon::FarForestSettings settings;
settings.density = forest_density;     // od 0 do 1 nad lądem
settings.strip_texture = strip;
poligon::FarForest far_forest(renderer, land.GetInfo(), settings);
// co klatkę, przed BeginFrame:
far_forest.Update(camera.position, streamer.GetAttached(plant_source));
// między BeginFrame a EndFrame:
far_forest.Draw(renderer);
```

- Pasy są rysowane na łatach w promieniu `radius` (7) od łaty kamery, które nie mają roślin (łaty podane do `Update`), i wtapiają się ditheringiem, jak poziomy szczegółów, na `fade_width` metrach (300) od prostokąta wokół łat z roślinami.
- Jedna siatka trzyma pasy wszystkich łat: jedno wywołanie rysowania w przebiegu głębi i sceny, żadnego w cieniach (nie rzucają cienia; leżą poza zasięgiem cieni). Pasy każdej łaty są robione raz i trzymane; siatka jest składana na nowo, gdy zmieni się łata kamery albo łaty z roślinami (kopia). Są oświetlone jak ziemia zwrócona w górę, tak jak korony widziane z daleka, z mgłą i zamgleniem sceny. Materiał to własny shader silnika (`far_forest.material.hlsl`, budowany i osadzany jak materiał standardowy); `GetMaterial()` zmienia jego kolor albo `fade_width`.
- Tylko rysowane: nic nie dotyka stanu gry.
- Koszt: 216 łat lasu wszędzie (27 648 kawałków pasów) w 1920 x 1080 na GTX 980, 0,1 do 0,2 ms na klatkę, patrząc wzdłuż ziemi i ze 150 m w górze.
- Przykład `examples/world/far_forest`; test `tests/world/far_forest_test.cpp` (pasy tylko na łatach lasu bez roślin w promieniu, siatka robiona tylko przy zmianie łat, las na horyzoncie w jego stronę i nic w stronę gołej połowy, wtapianie).
- Ograniczenia: dolne krawędzie pasów idą po grubych wysokościach tła, więc wobec dokładniejszego lądu trzymanych łat mogą stać trochę za wysoko albo za nisko (`sink` ukrywa pierwsze); pas jest płaski, więc z dużej wysokości linie widać jako linie. `forest_scene` nie ma dalekiego lasu: jego reguły sadzą drzewa tylko do 1,2 km od startu, w oknie roślin.

## W forest_scene

Sosna, świerk, brzoza i dąb mają impostory w `poligon-assets/source/impostors` (wypalone przez `impostor_baker ... --keep-origin`). Ich poziomy: pełna siatka do 28 m, średnia do 70 m, niska do 150 m, impostor do 1700 m, każdy z przejściem na ostatniej dziesiątej części. Duże drzewa stoją teraz do 1200 m od startu (około 55000; podszyt zostaje w promieniu 250 m, fizyka 500 m), a otwarty klin na wschód od startu kończy się na 400 m, więc daleki las widać w panoramie. Zmierzone (bez okna, release, 150 klatek): 7,7 ms ze skraju wzgórza z lasem po horyzont (9,9 ms z siatkami do 450 m i niczym dalej), 13,1 ms w lesie.

## Drzewa forest_scene

Sosna, świerk, brzoza, dąb (każde w dwóch drzewach, drugie z przepisu kończącego się na `_b`, z innym ziarnem, wysokością i rozgałęzieniem, sadzone po połowie gęstości w tych samych kępach), młoda sosna i młody świerk, wszystkie generowane przez `tools/assets/make_tree.mjs` z przepisów w `tools/assets/trees/` (zob. [rendering.md](rendering.md)), każde z trzema poziomami zrobionymi z tego samego drzewa. Gałązki: Poly Haven `fir_tree_01` (świerk) i `pine_tree_01` (sosna), gałązki osiki i dębu z EZ-Tree; kora: Poly Haven `fir_tree_01` (świerk), ambientCG `Bark014` (sosna), kora brzozy i dębu z EZ-Tree; wszystko CC0 albo dostarczane z EZ-Tree (MIT).

Trójkąty na poziom:

| | pełny | średni | niski |
|---|---|---|---|
| sosna 24 m | 20600 | 7900 | 2750 |
| świerk 20 m | 12000 | 4400 | 1900 |
| brzoza 17 m | 13400 | 5300 | 1900 |
| dąb 18 m | 13600 | 5500 | 1900 |
| młoda sosna 5 m | 12600 | 5000 | 1800 |
| młody świerk 4 m | 6500 | 3700 | 640 |

Skany z Poly Haven, które zastąpiły, miały od 33000 do 193000 trójkątów w pełnym detalu i do 15500 na najniższym poziomie. Mapy szorstkości gałązek z Poly Haven nie są używane: z nimi igły wyglądały na mokre i odbijały niebieskie niebo.

## Robienie uproszczonych poziomów pobranego drzewa

Dla modeli niegenerowanych przez `make_tree.mjs`: `tools/assets/simplify_model.py` ze słowem `foliage`:

```
blender -b --factory-startup -P tools/assets/simplify_model.py -- WEJŚCIE WYJŚCIE.gltf 0.1 foliage
```

- Pień i gałęzie są upraszczane przez zwijanie trójkątów, jak dotąd.
- Liście są traktowane inaczej. Zwijanie kartek liści przerzedza koronę, aż drzewo wygląda na łyse. Zamiast tego usuwana jest część kartek (dla tego samego pliku zawsze te same), a pozostałe są powiększane, żeby korona zakrywała tę samą powierzchnię. Przy jednej dziesiątej trójkątów sosna zachowuje sylwetkę.
- Siatka liczy się jako liście, gdy wszystkie jej materiały biorą przezroczystość z tekstury. Modele, w których liście i kora dzielą jedną siatkę, są zwijane w całości (takie były jacaranda i drzewo wyspowe z Poly Haven).
- Uproszczone poziomy używają materiałów pełnego modelu, dopasowanych po nazwie; `LoadModelFromFile(path, model, error, false)` czyta taki plik bez tekstur.
- Bez `foliage` skrypt najpierw zszywa narożniki leżące w tym samym miejscu: niektóre skany (`boulder_01` z Poly Haven) zapisują każdy trójkąt z własnymi narożnikami i zwijanie zatrzymuje się na nich za wcześnie.
- W `forest_scene` głaz, zestaw kamieni, pniak, przewrócony pień (do jednej dwunastej i jednej pięćdziesiątej trójkątów) oraz krzew `shrub_02` (z `foliage`) mają dwa prostsze poziomy w `poligon-assets/source/lods`, używane od 15 m i 45 m i rysowane do 150 m. Plik z kilkoma wariantami (zestaw kamieni ma sześć) jest łączony ze swoimi prostszymi plikami po nazwach węzłów.

## Ile to kosztuje: pomiary

`forest_scene`, około 3200 roślin i kamieni na 140 × 140 m, GTX 980, 1280 × 720, wszystkie efekty włączone, budowa release, czas klatki razem z pracą karty graficznej:

| | ms na klatkę |
|---|---|
| przed instancjonowaniem i poziomami szczegółowości | 34 |
| z nimi, obrazy cieni 2048 | 23 do 25 |
| obrazy cieni 1536 | 20 |
| obrazy cieni 1024 (tego używa `forest_scene`) | 16 |
| cienie wyłączone | 6,6 |

- Cienie są teraz zdecydowanie największym kosztem: każda kartka liści jest rysowana do czterech obrazów cieni, a koszt zależy od liczby pikseli cienia, nie od liczby trójkątów. Prostsze siatki dla cieni niewiele dają, bo powiększone kartki zakrywają tę samą powierzchnię.
- Uruchomienie bez okna mierzy całą klatkę tylko wtedy, gdy kończy się odczytaniem klatki z karty; `forest_scene` to robi. Bez tego czas obejmuje jedynie przekazanie pracy karcie.
- Na terenie Batorza z około 21000 rozmieszczonych rzeczy (bez okna, release, 150 klatek): 21,4 ms w lesie i 21,0 ms na starcie z pobranymi drzewami; 18,6 i 16,8 ms z generowanymi. Pomijanie po jednym rodzaju pokazało, gdzie idzie czas: same sosny kosztowały 5,4 ms, wszystkie drzewa razem około 12 ms, kamienie, głazy i przewrócony pień (skany z 40000 do 83000 trójkątów, bez prostszych poziomów) około 5 ms. Z prostszymi poziomami dla nich (niżej) oba widoki zajmują 14,9 ms.

## Znane ograniczenia

- Części mieszane rysują się po jednej: nadają się na dziesiątki lub setki, nigdy na liście (`blend_as_cutout` w liście assetów).
- Bez wiatru.
- Rośliny rozmieszcza wywołujący; reguły zależne od wysokości terenu, nachylenia i rodzaju podłoża przyjdą razem z terenem.
- Odrzucanie działa na procesorze, roślina po roślinie. Wystarcza dla dziesiątek tysięcy roślin; kilometr kwadratowy gęstego poszycia będzie go potrzebował na karcie graficznej.
- Jeszcze niezbudowane sposoby na tańsze cienie: odświeżanie dalekich kaskad tylko co kilka klatek oraz pełne bryły zastępcze koron w dalekich kaskadach.

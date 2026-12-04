# Teren

Kształt terenu jako mapa wysokości, skąd się bierze i jak prawdziwe dane wysokościowe stają się terenem gry.

Nagłówki: `poligon/world/height_map.h`, `poligon/world/terrain.h`, `poligon/world/terrain_generator.h`, `poligon/world/water_shapes.h`, `poligon/world/land_import.h` (strona narzędzi). Narzędzie: `terrain_tool`. Przykłady: `examples/world/terrain`, `examples/world/terrain_generator`, `examples/world/simple_land`, `examples/world/land_import`, `examples/world/lake_bed`, `examples/world/river`. Testy: `tests/world/height_map_test.cpp`, `tests/world/terrain_render_test.cpp`, `tests/world/terrain_generator_test.cpp`, `tests/world/land_import_test.cpp`, `tests/world/land_reference_test.cpp`.

**Stan (2026-12-03):** rdzeń terenu (rysowanie, łaty i streaming, warstwy podłoża z wag, kolizje, woda) nie wie, skąd pochodzą dane. Ląd daje **źródło** po stronie narzędzi: mapa wysokości (płaska, z pliku, wyrzeźbiona pędzlami) z nazwanymi mapami z obrazków i wodą z maski albo wielokątów, czyli przypadek domyślny i najprostszy, albo generator terenu, który symuluje wypiętrzanie, erozję rzeczną i zboczową, krople deszczu i jeziora. Każde źródło daje ten sam wynik (wysokości, nazwane mapy, wodę), cięty na łaty przy wypiekaniu lądu; wydana gra nie zawiera żadnego źródła, tylko wypieczone łaty. Reguły podłoża, roślin i roślin przyziemnych czytają mapy po nazwie. Nie zrobione: strumienie jako woda, wygładzanie zmiany między rozmiarami kafli.

## Rdzeń i źródła lądu

Decyzja autora z 2026-12-03, dla gry szybowcowej na 32 x 32 km prawdziwych danych:

| Część | Gdzie | Co |
|---|---|---|
| Rdzeń | strona gry, `poligon_world` | rysowanie, łaty i streaming, warstwy podłoża z wag, kolizje, woda, reguły czytające mapy (`MapConditions`), wypieczony ląd czytany z plików (`LandFromFiles`), ląd poziomu (`LevelLand`) |
| Źródła | strona narzędzi, `poligon_world_build` (`engine/src/world/build/`) | ogólny import (`land_import.h`), generator terenu (`GenerateTerrain`, `LoadOrGenerateTerrain`, `FindLakeViewpoint`), ląd cięty z całych map (`LandFromMaps`) i wypiekanie świata poziomu (`CookLevelWorld`, `CookLevelLand`, `GenerateLevelTerrain`, pamięć podręczna) |

- **Wspólny wynik** to `TerrainMaps` (`terrain_generator.h`): mapa wysokości, siatka map, mapy dane przez źródło (mapy generatora mają własne pola, `water_level`, `flow`, `moisture`, `sediment`, `rock`, `water_distance`; każda inna jest w `named_maps`, jak `forest` czy `field` z importu) i jeziora. Mapa, której źródło nie dało, jest pusta i nic nie kosztuje: łata trzyma tylko mapy, które są (`TerrainMaps::ListMaps`, `LandInfo::map_names`).
- **Ląd robi tylko strona narzędzi.** Wypiekają go edytor, `poligon release`, `asset_cooker --level` i narzędzia na `poligon_engine`; program gry czyta wypieczone łaty (`LevelLand::Open` z pustym `LevelLandSettings::cooker`, pusty `ApplicationConfig::land_cooker`) i gdy lądu brak albo jest nieaktualny, mówi, jak go wypiec. `poligon release` wypieka lądy poziomów przed ich rozegraniem ([project.md](project.md)). Przykład albo narzędzie, które chce po staremu, podaje `&CookLevelLand`.
- **Stare nazwy zostają.** Funkcje generatora mają te same nazwy i nagłówek (`terrain_generator.h`); przeszedł tylko ich kod na stronę narzędzi, więc program, który je woła, linkuje `poligon_engine` (albo `poligon_world_build`). `LandFromHeightMap` i jej `CookLand` zostają po stronie gry jak dotąd: cooker świata wstrzymanego portu theHunter linkuje samo `poligon_runtime` (decyzja autora z 2026-12-03).
- **Duże mapy:** nic w rdzeniu nie zakłada rozmiaru. Ląd to łaty z pozycjami w double, tło co 64 m i okna wokół kamery; mały ląd jest szczególnym przypadkiem tej samej drogi. Map 200 x 200 km teraz nie robimy (źródło trzyma wtedy cały ląd w pamięci podczas wypieku, do 16385 punktów na bok: 32 km co 2 m), tylko ich nie blokujemy.
- **Co do bitu:** `land_reference_test` generuje ląd, tnie go na łaty z wagami podłoża z reguł na każdej mapie generatora, sadzi na nich rośliny i porównuje trzy hashe z liczbami, które dawał kod przed podziałem (spisanymi z buildu commita b328bb7): te same. `terrain_generator_test` dalej porównuje swój zapisany plik. `forest_scene` (release) zbudowany z tamtego commita i po podziale, uruchomiony na starcie przez 300 ticków, dał ten sam obraz co do bitu i wypisał te same rośliny, instancje i skrzynki. Czas na medium (1920 x 1080, GTX 980, najlepszy z przebiegów po 800 klatek, oba programy na przemian, 2026-12-03), przed i po: start 9,1 i 9,4 ms, las 9,2 i 9,2, brzeg 6,3 i 6,4, tył 9,4 i 9,3: w granicach szumu (ten sam program różnił się między przebiegami do 0,8 ms).

## Ląd z wysokości: najprostszy ląd i ogólny import

Poziom, którego ląd pochodzi z mapy wysokości, mówi `land heights` ([assets.md](assets.md), Plik poziomu); `LoadLevelLandHeights` (`land_import.h`, strona narzędzi) robi z tego wspólny wynik przy wypiekaniu świata:

```
land heights
land.size 2048 1024            # płaski ląd, metry w x i z (jedna liczba: kwadrat); land.height jego wysokość
land.heights terrain/h.png     # albo wysokości z pliku, względem poziomu
land.spacing 2                 # metry między punktami wysokości (domyślnie 1)
land.map_spacing 4             # metry między punktami map (domyślnie 2)
land.scale 0.01                # metry na jednostkę pliku; land.offset dodane metry
land.raw 4097 4097 u16         # punkty pliku raw w x i z i format (u16, f32; najmłodszy bajt pierwszy)
land.map forest masks/f.png    # nazwana mapa: jasność obrazka, od 0 do 1
land.water_mask masks/w.png    # woda tam, gdzie obrazek jest jaśniejszy niż połowa
land.water lakes.txt           # woda z wielokątów
land.water_depth 2             # metry wkopania pod środkiem wody; land.water_shore 6, na ilu metrach się pogłębia
land.water_bed natural         # dno jezior, które nie mówią o swoim: dish (domyślnie, misa) albo natural
land.water_bank 0.3            # o ile metrów brzegi stoją nad wodą (domyślnie 0); land.water_bank_slope 2 metry w poziomie na metr w dół
```

- **Najprostszy ląd**, domyślny w Add land edytora: płaski, potem kształtowany pędzlami (raise, flatten, smooth) i malowany warstwami podłoża. Warstwa z `strength 0` leży tylko tam, gdzie ją namalowano; resztę pokrywa warstwa 0. Bez generatora, map i reguł. Przykład: `examples/world/simple_land`.
- **Wysokości z pliku** (`ImportHeightMap`): PNG 16- albo 8-bitowy (pierwszy kanał, przez stb_image), TIFF (`LoadTiffSamples`: little-endian, bez kompresji, w paskach, jeden kanał, 8- albo 16-bitowe liczby bez znaku albo 32-bitowe zmiennoprzecinkowe; skompresowane są odrzucane z powodem, konwertuje je skrypt gry, decyzja autora z 2026-12-03) albo plik raw `u16` lub `f32` (każde inne rozszerzenie; bez `land.raw` kwadrat z długości). Wysokość = wartość x `scale` + `offset`. Wiersz 0 to pierwsza krawędź lądu (z = 0, północ), jak w plikach Geoportalu.
- **Nazwane mapy** (`ImportMaskPicture`): obrazek dowolnego rozmiaru rozciągnięty na cały ląd, róg na róg, mieszany między pikselami; jego jasność od 0 do 1 na siatce map. Reguły pytają o nią po nazwie: `map forest 0.5 1 0.05`.
- **Woda** (`AddWater`): z maski (jaśniejsze niż połowa) albo z wielokątów, pliku tekstowego `poligon-water 1` z blokami `water [POZIOM]` i wierszami `point X Z` (metry na mapie; co najmniej trzy punkty; reguła parzystości). Każdy połączony kawałek wody to jezioro: jego poziom to poziom podany przy wielokącie, a bez niego najniższy grunt na brzegu (w danych laserowych jezioro to płaski grunt: woda leży na nim); grunt pod nią jest wkopany o `water_depth`, pogłębiając się na `water_shore` od brzegu, nigdy nie podnoszony (decyzja autora z 2026-12-03). Daje `water_level` (jeden punkt mapy za brzeg, jak u generatora), `water_distance` (odległość chamferowa, najwyżej 1000 m) i jeziora, które rdzeń rysuje jako powierzchnie wody jak wygenerowane.
- **Jeziora z własnymi ustawieniami** (2026-12-03): blok pliku wielokątów może podać swojemu jezioru `depth` (metry w środku), `shore` (metry) i `bed` (`dish` albo `natural`); czego nie poda, bierze z lądu (`land.water_depth`, `land.water_shore`, `land.water_bed`). Plik zapisuje z powrotem `WriteWaterShapes` (liczby tak krótkie, jak czytają się dokładnie), a rysuje edytor ([editor.md](editor.md), Land, Water).

  ```
  poligon-water 1
  water          # poziom z brzegu
  depth 6        # 6 m w środku
  shore 12       # płycizna przy brzegu szeroka na 12 m
  bed natural
  point 130 256
  ...
  ```
- **Dna** (`WaterBed`): *dish* (misa) to to, czym było każde jezioro dotąd: wkopane o `depth`, pogłębiające się na `shore` od brzegu, dalej płaskie. Dno *natural* idzie za odległością od brzegu (odległość chamferowa wygładzona na około 2 m): płycizna szeroka na `shore` metrów schodzi do jednej piątej głębokości, potem dno schodzi do pełnej głębokości w punkcie najdalszym od brzegu, każda część gładką krzywą (bez progu, płasko w środku); nigdy nie jest głębsze niż jedna piąta drogi od brzegu do środka, więc staw szeroki na 20 m ma najwyżej 2 m. *Koryto* (`bed channel`, 2026-12-04, przede wszystkim dla rzek) schodzi pod wodę z nachyleniem skarpy (`bank_slope`) do głębokości `depth` i niżej jest płaskie, więc brzeg wody jest wyraźny: przy brzegu 0,5 m i skarpie 1:2 woda metr od brzegu ma 0,5 m. Stare pliki i poziomy (bez `bed`) zostają misą i dają ten sam ląd co do bitu (`land_import_test` porównuje dwa hashe spisane z kodu commita d52c3c9); jeziora narysowane w edytorze dostają `bed natural` (decyzja autora z 2026-12-03). `forest_scene` ma jeziora generatora, które się nie zmieniają.
- **Brzegi** (decyzja autora z 2026-12-04): `bank` (metry) i `bank_slope` (metry w poziomie na metr w dół) w bloku jeziora albo rzeki, a bez nich `land.water_bank` i `land.water_bank_slope` lądu (0 i 2). Poziom jeziora z brzegu i rzeki z brzegów jest o `bank` niższy, a grunt obok wody schodzi do niej po `bank_slope` (nigdy nie podnoszony; do 60 m). Jezioro narysowane jako kształt jest mierzone od samego konturu, po obu stronach: skarpa wznosi się od konturu, a jej nachylenie biegnie dalej pod wodą, więc brzeg wody leży na konturze, a nie na schodkach siatki wysokości (jezioro z maski jest mierzone od jej punktów). Stare pliki nie mają brzegu: woda stoi na gruncie brzegu jak dotąd (dane laserowe pokazują samą wodę). Woda rysowana w edytorze dostaje brzegi: jezioro 0,3 m i 1:8 (łagodne zejście), rzeka 0,5 m i 1:2.
- **Woda leży na lądzie tak, jak zostawiły go pędzle** (decyzja autora z 2026-12-03): pociągnięcia poziomu, które zmieniają wysokość (raise, flatten, smooth; [assets.md](assets.md), Ląd poziomu) i sięgają wody (`FindWaterStrokes`, `water_shapes.h`: do 2 m od prostokąta wielokąta albo od pociągnięcia znalezionego wcześniej, bo zatoka wykopana przez nie też jest wodą; przy masce wody wszystkie), są kładzione na cały ląd przy wypiekaniu (`PutLandStrokes`), a wodą jeziora jest wszystko, co leży niżej niż jego poziom i się z nim łączy (cztery sąsiady): zatoka przekopana przez brzeg się wypełnia, dno podniesione ponad lustro jest wyspą, dół wykopany z dala od jeziora zostaje suchy, a grunt dokładnie na poziomie wody jej nie przepuszcza (zatoka musi przeciąć brzeg). Poziom jeziora i jego dno biorą się z lądu sprzed pociągnięć, więc pędzle nigdy nie ruszają lustra; łaty trzymają wysokości bez pociągnięć, które ląd kładzie przy czytaniu, jak dotąd. Woda zalewająca niską dolinę połączoną z jeziorem to poprawna fizyka, ale łatwo zrobić to przez przypadek: edytor mówi, gdy wody jest ponad dwa razy więcej niż narysowanych konturów (`water.lakes`). Bez pociągnięć i z poziomami z brzegu woda to narysowane wielokąty, jak dotąd; poziom podany wyżej niż grunt brzegu zalewa teraz to, co wokół leży niżej (dotąd: ściana wody).
- **Rzeki** (2026-12-03): blok `river` tego samego pliku to oś rzeki od źródła do ujścia: `point X Z SZEROKOŚĆ` (szerokość jej wody w tym miejscu, w metrach), a `level L` po punkcie podaje jej poziom w nim; `depth`, `shore` i `bed` jak u jeziora, czego nie poda, bierze z lądu. Numer bloku wśród bloków swojego rodzaju to jego numer w edytorze (jezioro N, rzeka N).

  ```
  river
  bed natural
  point 512 40 12      # źródło, szerokie na 12 m
  level 100.5          # poziom podany tutaj
  point 520 300 14
  point 515 950 22     # ujście
  ```

  - **Jej oś** to gładka krzywa przez jej punkty (`RiverCurvePoint`, `water_shapes.h`: centripetalny Catmull-Rom, przez każdy punkt, bez pętli i przestrzałów; wybór autora z 2026-12-04 zamiast krzywych Béziera z uchwytami), więc zakręty są okrągłe; rzeka z danych z gęstymi punktami zachowuje swój bieg.
  - **Jej woda**: oś jest cięta na stacje co kilka metrów (pół szerokości, od 1 do 20 m); szerokość zmienia się płynnie między punktami. Punkt jest jej wodą, gdy leży bliżej osi niż pół szerokości; dno jest wkopane jak u jeziora, według odległości od brzegu wody (misa, dno natural nigdy głębsze niż jedna piąta połowy szerokości, albo koryto); poza wodą brzegi są ścinane do poziomu skarpą o nachyleniu `bank_slope` (domyślnie 1:2) tam, gdzie grunt stoi wyżej (do 60 m; decyzja autora z 2026-12-03); woda nigdy nie podnosi gruntu. Gdzie wpada do jeziora, jej dno biegnie dalej przez płyciznę jeziora (głębsze z dwóch den), więc na ujściu nie leży wał płycizny brzegu jeziora; woda jest tam jeziora.
  - **Jej poziom** w każdej stacji (decyzja autora z 2026-12-03): między dwoma punktami z podanym poziomem liniowo wzdłuż osi; gdzie indziej o `bank` poniżej najniższego gruntu pierścienia tuż za jej wodą przy tej stacji (punkty obok wody, jak brzeg jeziora: w danych laserowych rzeka to płaski pas, więc z brzegów, nie z dna); potem nigdy nie rośnie w dół biegu, jest wygładzany na siedmiu stacjach i nigdy nie przekracza tego pierścienia, więc nie przelewa się przez brzeg. Poziom podany wyżej niż brzegi zalewa to, co wokół leży niżej, jak u jeziora; edytor ostrzega, także przy spadku ponad 5% (bystrzy i wodospadów się nie robi).
  - **Połączenia**: rzeka, której ujście leży w jeziorze albo w wodzie innej rzeki, bierze poziom tej wody w tym miejscu; tak samo ta, której źródło w niej leży (wypływ); odbiorcy są liczeni najpierw (pierścień rzek jest przecinany). Woda, do której wpada, stojąca wyżej niż jej własne poziomy podnosi ją przy ujściu (płynęłaby pod górę): `River::raised` mówi o ile, a edytor ostrzega. Jej woda jest rysowana od i do brzegu tamtej wody (`River::start_left` ... `end_right`, wzdłuż każdego brzegu), więc przezroczysta woda nie rysuje się dwa razy. Wysp, starorzeczy i jazów się nie robi (jaz to dwie rzeki z poziomami).
  - **Co daje**: `TerrainMaps::rivers` (`River`: stacje z położeniem, szerokością i poziomem, przycięte końce, powierzchnia wody) i w wypieczonym świecie `LandInfo::rivers` (plik świata `poligon-world 4`; wersje 2 i 3 dalej się czytają). `water_level` trzyma poziom rzeki w każdym jej punkcie, więc `water_depth` i `water_distance` znają rzeki jak jeziora, a nazwana mapa `river` ma 1 na wodzie rzeki (reguły mogą o nią pytać: `map river 0.5 1 0.1`). Woda idzie za pociągnięciami przy niej jak u jeziora.
  - **Jej powierzchnia** (`WaterPatchSource`, `poligon/world/water.h`): wstęga wzdłuż osi z wierzchołkiem na każdym brzegu każdej stacji na jej poziomie, więc opada z wodą, niezależna od siatki lądu i cięta na łaty streamingu (kawałek każdej łaty przycięty do jej kwadratu: rzeka długa na 30 km jest streamowana jak ląd); sięga 1 m za każdy brzeg, pod skarpę. Rzeki rysują się przed jeziorami, te kończące się wyżej najpierw. Woda silnika poszerza wstęgę węższą niż około półtora piksela do tej szerokości, w swoim etapie wierzchołków (`water.material.hlsl`), więc rzeka widziana z szybowca nie migocze ani się nie rwie. Ta sama woda co jeziora, bez płynięcia; spadek do 5% (3 stopnie) niczego nie zmienia w odbiciach, refrakcji ani miękkim brzegu, które biorą kierunek w górę i głębokość pod każdym pikselem. Jeziora przechodzą przez ten etap wierzchołków bez zmian: `forest_scene` (release) dał ten sam obraz co do bitu przed i po, a na medium (1920 x 1080, GTX 980, najlepszy z dwóch przebiegów po 800 klatek, na przemian, 2026-12-03) start 9,1 i 9,3 ms, las 9,3 i 9,3, brzeg 6,4 i 6,5, tył 9,6 i 9,6: w granicach szumu.
  - Przykład: `examples/world/river` (dolina opadająca 1%, rzeka od źródła do jeziora z dopływem, poziomy z brzegów; obraz z 300 m). Testy: `land_import_test` (wiersze rzeki czytane i zapisywane z powrotem, błędne odrzucane; na pochyłym lądzie poziomy nigdy nie rosną, z brzegów, woda między brzegami, rzeka kończy się na poziomie jeziora, a dopływ na poziomie rzeki, woda dopływu przycięta na brzegu rzeki, mapa `river`, głębokość i odległość wody; na płaskim lądzie podane poziomy wzdłuż osi, dno wkopane pod nie, brzegi ścięte 1:2; brzegi czytane i zapisywane z powrotem, krzywa przez punkty odchodząca od cięciwy, jezioro 0,3 m pod płaskim lądem ze skarpą 1:8, rzeka przez nie podniesiona o 0,2 m i mówiąca o tym, jej dno biegnące w jezioro bez wału; przekrój koryta) oraz `editor_draws_lakes` i `editor_draws_lakes_window` (rzeka narysowana, jej szerokość przeciągnięta, poziomy podane, zbudowana).
- **Jak pędzle spotykały wodę z importu dotąd** (sprawdzone 2026-12-03): pociągnięcia były kładzione tylko na wypieczone łaty, a woda (`water_level`, jej powierzchnie) zostawała z wypieku: dno podniesione ponad lustro wystawało z wody, ale powierzchnia jeziora i mapa głębokości zostawały; dół wykopany obok brzegu wypełniał się wodą tylko w obrębie 16-metrowych kwadratów wody, dalej zostawał suchy; rośliny według głębokości szły za nowymi wysokościami. Teraz woda jest robiona od nowa z pociągnięciami przy wypiekaniu lądu.
- Wypiekany jak ląd generowany: świat poziomu jest cięty na łaty z wagami jego warstw (`CookLevelWorld`); `HashLevelWorld` nazywa jego ustawienia, obrazki i plik wysokości przez rozmiar i czas, więc zmieniony obrazek wypieka go od nowa, a plik wielokątów i pociągnięcia zmieniające wysokość (gdy jest woda) przez to, co mówią: pociągnięcie zmieniające wysokość przy wodzie czyni ląd nieaktualnym, pociągnięcie podłoża albo roślin, albo z dala od wody, nie (format hasha 5: światy wypieczone wcześniej narzędzia wypiekają od nowa). Edytor trzyma niezapisane wielokąty i pociągnięcia w `Level::held_files` i ląd jest wypiekany z nimi (`Level::ReadText`). Przykład: `examples/world/land_import` (wysokości jako 16-bitowy raw, maska lasu, jezioro; drzewa tam, gdzie forest > 0,5). Przykład: `examples/world/lake_bed` (jezioro natural głębokie na 6 m z płycizną 12 m i misa, zapisane przez `WriteWaterShapes`, zatoka wykopana pociągnięciem; wypisuje dno w przekroju jeziora, jeziora i gdzie rośnie trzcina). Test: `land_import_test` (każdy format tak samo, maska rozciągnięta, woda z maski i z wielokąta z poziomem, wkopana głębokość, łaty równe wycinkom całego lądu, przeczytane z wypieczonych plików, reguła na nazwanej mapie sadzi tylko w lesie, płaski ląd bez map, `LevelLand` bez cookera, stare poziomy bez zmian; stare pliki wody co do bitu; nowe linie pliku wielokątów czytane i zapisywane z powrotem, błędne odrzucane z numerem linii; misa o własnej głębokości i misa z głębokością lądu, jezioro natural głębokie na 6 m w środku, 0,28 m 3 m od brzegu, nigdzie nie zmieniające się o więcej niż 0,3 m na metr, mały staw płytszy; trzcina tylko tam, gdzie nowe dno jest 5 do 50 cm pod wodą; z pociągnięciami trzymanymi w poziomie: poziom bez zmian, wyspa, zatoka, suchy dół, wygładzone dno; pociągnięcia wysokości czynią ląd nieaktualnym, pociągnięcia podłoża nie; trzymane wielokąty zamiast pliku), `editor_imports_land` (polecenia edytora) oraz `editor_draws_lakes` i `editor_draws_lakes_window` (jeziora rysowane w edytorze).
- **Nie w silniku:** własne formaty Geoportalu i BDOT10k; skrypt gry zamienia je na te pliki. Czytnik TIFF i `HeightMap` zostają.

## Rysowanie

```cpp
poligon::TerrainConfig config;
config.origin = {-3000.0f, -280.0f, -3000.0f};       // położenie pierwszego punktu mapy w świecie
config.material.colors = renderer.CreateTextureArray(layer_colors, 4);         // jeden obraz na warstwę
config.material.normals = renderer.CreateTextureArray(layer_normals, 4, data); // data: is_color = false
config.material.layer_count = 4;
config.material.weights[0] = renderer.CreateTexture(weights[0], data);         // z MakeTerrainLayerWeights
poligon::Terrain terrain(renderer, height_map, config);
// co klatkę, między BeginFrame a EndFrame:
terrain.Draw(camera);
```

- Teren nie jest jedną siatką. Jest rysowany jako kwadratowe **kafle** z drzewa kwadratów: cała mapa to jeden kwadrat; kwadrat bliższy kamerze niż jego rozmiar razy `TerrainConfig::detail` dzieli się na cztery, aż do najmniejszego rozmiaru (64 oczka mapy wysokości). Pod kamerą jest wierzchołek na każdy punkt mapy; zbocze odległe o kilometry to kilka zgrubnych kwadratów. Mapa 6 × 6 km z punktem co metr to 36 milionów punktów, a rysuje się ją kilkuset kaflami.
- Każdy kafel to ta sama płaska siatka 64 × 64 oczek. Shader wierzchołków (ścieżki terenu, `entry_vertex_terrain.hlsli`) podnosi każdy wierzchołek na wysokość terenu, odczytaną z obrazu, który trzyma całą mapę na karcie graficznej (16 bitów na punkt: 72 MB dla 6000 × 6000). Z mapy nigdy nie buduje się siatki.
- Tam, gdzie drobny kafel styka się ze zgrubnym, ich krawędzie nie pasują dokładnie. Każdy kafel ma **fartuch**, zwisający brzeg, który zasłania szczeliny.
- Kierunek, w który zwrócony jest grunt, jest wyliczany dla każdego piksela z obrazu wysokości (`SampleTerrainLayers` w `poligon/terrain.hlsli`), więc dalekie zgrubne kafle są cieniowane równie dokładnie jak bliskie.
- Wygląd (`TerrainMaterial`): do ośmiu warstw podłoża mieszanych obrazami wag (patrz Warstwy podłoża niżej); każda tekstura jest czytana we własnym rozmiarze i `far_tile_scale` razy większa (domyślnie 7), a większy odczyt przejmuje z odległością, co ukrywa powtarzanie; zbocza między `steep_start_degrees` a `steep_end_degrees` przechodzą w `steep_color` (tylko w trybie wag).
- Oświetlenie jest wspólne z siatkami (`lighting.hlsli`): słońce, cienie we wszystkich czterech kaskadach, światło nieba, przyciemnianie zagłębień, mgła.
- `Terrain::GetHeight(x, z)`, `GetNormal`, `GetSlopeDegrees` odpowiadają dla pozycji w świecie; `GetStats()` liczy kafle według rozmiaru.
- Pod `Terrain` jest `Renderer::CreateTerrain` / `DrawTerrain(terrain, material, patches, count)`; wszystkie kafle jednego wywołania kosztują jedno polecenie rysowania na przebieg, a każdy jest odrzucany osobno.

## Co zasłaniają wzgórza

`TerrainOcclusion` (`poligon/world/terrain_occlusion.h`) pomija w obrazie to, co zasłania teren (occlusion culling przez teren). Kod własny: żadna biblioteka nie obejmuje pola wysokości widzianego z jednego punktu i sprawdzanego z pudełkami na procesorze. Przykład: `examples/world/terrain_occlusion`.

- Horyzont: z kamery, w 512 kierunkach, teren jest śledzony do 4096 m krokami połowy rozstawu podłogi (32 m), a każdy krok zachowuje najstromsze dotąd nachylenie (wzniesienie przez odległość). Budowany na procesorze, przebudowywany tylko, gdy kamera przesunie się o więcej niż 0,25 m; deterministyczny, nic nie jest czytane z karty graficznej.
- Budowany z `LandInfo::occlusion_floor`: w punktach tła (co 64 m) najniższa wysokość terenu w promieniu 64 m od każdego (z czterech kwadratów wokół; `MakeOcclusionFloor`, liczona przy wypiekaniu terenu, `poligon-world 2`). Mieszana między punktami nigdy nie wznosi się ponad teren, więc horyzont może być niższy od prawdziwego, nigdy wyższy, i nic widocznego nie znika. Grzbiety węższe niż około 128 m w niej przepadają.
- `IsHidden(box)`: prawda, gdy pudełko leży pod horyzontem we wszystkich kierunkach, które obejmuje jego rzut, mierzonym tylko względem terenu bliższego niż pudełko (dwa kroki zapasu); jego najstromsze nachylenie od oka to nachylenie wierzchu w najmniejszej odległości (wierzch nad okiem) albo w największej (wierzch pod okiem).
- `Vegetation::SetOcclusion` i `Terrain::SetOcclusion`: zasłonięte komórki roślin i kwadraty terenu rysowane są tylko jako rzucające cień, jak dotąd komórki poza widokiem (`InstanceOptions::draw_in_view` false; `Renderer::DrawTerrain` też przyjmuje opcje), więc cienie się nie zmieniają. Liczone w `VegetationStats::cells_hidden_by_terrain` i `TerrainStats::patches_hidden`. `forest_scene` używa tego dla drzew, roślin przyziemnych i terenu; słowo `noocclusion` to wyłącza, a program wypisuje, co zostało zasłonięte.
- Zysk na GTX 980 w 1920 x 1080 (800 klatek, z wobec bez): 0 do 0,1 ms w medium i 0,1 do 0,3 ms w high w czterech mierzonych widokach i dwóch widokach z grzbietem przed kamerą (`0 400 0 0`: zasłonięte 1511 z 4140 komórek; `400 -400 180 0`: 926). Mało, bo to, co tu zasłaniają wzgórza, to głównie dalekie drzewa rysowane jako impostory, już tanie; będzie miało większe znaczenie przy większej szczegółowości w oddali.
- Test: `tests/world/terrain_occlusion_test.cpp` (podłoga nigdy nie wznosi się ponad teren; za wzgórzem 50 m wysokim i 300 m szerokim pudełko jest zasłonięte, przed nim nie, wieża wyższa od jego szczytu nie, bez podłogi nic; komórka roślin za nim nie jest rysowana w obrazie, a ta przed nim tak: 4 instancje w widoku z 8; oba backendy).

## Fizyka

- `PhysicsWorld::AddHeightField(heights, size, spacing, origin)` robi grunt z kwadratowej siatki wysokości. Chodząca postać, bryły i promienie traktują go jak każdy inny grunt.
- Przy dużej mapie fizyce daje się tylko część, w której coś się dzieje (`CropHeightMap`): `forest_scene` używa 1 × 1 km wokół startu gracza, z płotami na brzegu.

## W forest_scene

`forest_scene` generuje domyślny teren przy pierwszym uruchomieniu, a potem wczytuje go z `build/terrain_cache`. Gracz startuje na łagodnym terenie 150 do 500 m od największego jeziora, jak najwyżej nad nim (do 40 m) tak, by środek jeziora był widoczny, patrząc na nie; tam jest początek układu świata. Siedem warstw podłoża idzie za mapami: omszała ściółka leśna wszędzie, sucha ściółka w plamach na suchszym terenie, trawa na polanach, błoto tam, gdzie zbiera się woda, i wzdłuż brzegu, piasek i żwir na linii brzegu i w płytkiej wodzie, drobne kamienie na dnie jeziora, skała na stromych miejscach. Rośliny pochodzą z reguł sadzenia jego poziomu i są strumieniowane wokół kamery ([vegetation.md](vegetation.md), [streaming.md](streaming.md)), żadne na zboczu powyżej 33 stopni ani w jeziorze, z polaną od startu w dół do jeziora. Jeziora są powierzchniami wody (`CreateLakeSurfaces`, patrz etap wody w [rendering.md](rendering.md)). Drzewa rzucają cienie do 65 m. Wybór startu i polana to własny kod sceny.

## Teren generowany

Nagłówek: `poligon/world/terrain_generator.h`. Przykład: `examples/world/terrain_generator`. Test: `tests/world/terrain_generator_test.cpp`. Od 2026-10-15 `forest_scene` stoi na terenie generowanym; dane Batorza i czytnik TIFF zostają.

Generator symuluje procesy, które kształtują prawdziwy teren, zamiast dodawać szum. Żadna biblioteka nie pasowała (sprawdzone 2026-10-15: fastscapelib ma GPL-3, RichDEM nie ma licencji, SimpleHydrology ma MIT, ale nie robi jezior, FastNoise2 ma MIT, ale jego ścieżki SIMD nie są powtarzalne co do bitu), więc to nasz kod według tych publikacji:

1. **Duża skala**, na zgrubnej siatce (`coarse_spacing`, 4 m): przebieg startuje od starszych, łagodnych wzgórz (`initial_relief`, `initial_hill_size`). Skorupa się wypiętrza (`uplift`, w szerokich plamach od 55 do 100% tej wartości); rzeki wcinają się według prawa mocy strumienia E = K A^m S (`erodibility`, `area_exponent`), rozwiązywanego niejawnie od ujść w górę (Braun i Willett 2013), więc każdy krok czasu jest stabilny; zbocza pełzną (`hillslope_diffusion`); woda spływa po terenie z każdym zagłębieniem wypełnionym po brzeg (Priority-Flood z epsilonem, Barnes, Lehman i Mulla 2014), a osad wniesiony do wypełnionego zagłębienia tam opada. Pod koniec przebiegu (`basin_start`) kilka nieregularnych niecek przestaje się wznosić (`basin_count`, `basin_radius`, `basin_sinking`), jak ląd nad uskokami albo topniejącym lodem; powstają w nich jeziora. Brzegi odpływowe (`outlet_edges`) zastępują teren, który ciągnie się za mapą: trzymają wysokości dawnych wzgórz i wznoszą się powoli, więc nie powstaje wzdłuż nich urwisko. Wynik jest skalowany do `relief` metrów.
2. **Mała skala**, na siatce wysokości (`spacing`, 1 m): zgrubny teren jest interpolowany (Catmull-Rom), dostaje nierówności `detail_height` (mniejsze na płaskim), luźny materiał zsuwa się wszędzie, gdzie zbocze przekracza `talus_degrees` (erozja termiczna, Musgrave, Kolb i Mace 1989), potem `droplets_per_square_meter` kropli deszczu spływa w dół najwyżej przez `droplet_steps` metrów, żłobiąc rynny i żleby i zostawiając materiał tam, gdzie zwalniają (Beyer 2015). Prędkość każdej kropli i jej cięcie na krok są ograniczone, a erozja wygasa przy brzegu mapy: bez tego stroma ściana sama się pogłębia w lej na setki metrów (raz się to zdarzyło, na pełnej mapie).
3. **Mapy**, na siatce map (`map_spacing`, 2 m): `water_level` (jeziora: zagłębienia wypełnione po brzeg, zostawiane, jeśli mają co najmniej `min_lake_area` i `min_lake_depth`; poziom sięga o jeden punkt za brzeg, żeby linia brzegu szła za wysokościami co 1 m), `flow` (metry kwadratowe, które spływają przez punkt, przepuszczane przez jeziora), `moisture` (z topograficznego wskaźnika wilgotności ln(a / tg nachylenia), Beven i Kirkby 1979, podnoszona przy wodzie), `sediment` (metry osadu z jezior, osuwania i kropli), `rock` (strome miejsca bez luźnej pokrywy i miejsca wymyte), `water_distance` i lista `lakes` (środek, poziom, powierzchnia, głębokość). `TerrainMaps::Sample` i `GetWaterDepth` czytają je w dowolnym miejscu.

- **Powtarzalność:** jeden wątek, własne liczby losowe (SplitMix64) i szum, bez fast-math. Te same ustawienia dają ten sam teren co do bitu; `terrain_generator_test` generuje dwa razy i porównuje skrót wszystkich map, sprawdza też zapisany plik. Budowa debug i release dały ten sam skrót.
- **Czas i rozmiar:** domyślne 6 × 6 km trwa około trzech minut w budowie `release` (duża skala około dwóch, krople większość reszty). `LoadOrGenerateTerrain(settings, folder, maps, generated, error)` trzyma wynik w pliku nazwanym skrótem ustawień i wersji generatora (`kGeneratorVersion`, podnoszona przy każdej zmianie wyniku) i wczytuje go w ułamku sekundy; plik ma 344 MB (wysokości i sześć map jako liczby 32-bitowe). `forest_scene` i `terrain_tool` trzymają go w `build/terrain_cache`.
- **Domyślny teren:** różnica wysokości 110 m, doliny rozgałęziające się co kilkaset metrów, 89% łagodniejsze niż 10 stopni i prawie nic bardziej strome niż 25 (teren miękki i stary, jak wyżyny lessowe wokół Batorza), dwa jeziora po 0,2 i 0,5 km2, około 8 m głębokości. Na takim terenie nie ma gołej skały; warstwa skały pokrywa tylko nieliczne strome ściany.
- **Dlaczego 6 × 6 km co 1 m:** tak samo jak mapa Batorza, więc rysowanie terenu, fizyka i zmierzone czasy klatek pozostają porównywalne; to duża skala co 4 m utrzymuje czas w minutach (co 1 m trwałaby 16 razy dłużej).
- **Uproszczenia:** sieć rzek jest ustalona przez zgrubną siatkę, więc koryta węższe niż około 8 m pochodzą tylko od kropli; jeziora nie mają własnego odpływu poza przelewaniem się przez brzeg, a woda nie paruje; nie ma lodowców, warstw skał o różnej twardości ani meandrujących rzek; strumienie nie są jeszcze powierzchniami wody (tylko jeziora).

## Warstwy podłoża

- `TerrainMaterial` miesza do 256 warstw (`kMaxTerrainLayers`: indeks warstwy to bajt), wszystkie w jednej tablicy tekstur; tryb wag używa warstw 0 do 7. Tablica tekstur z 256 warstwami działa na Direct3D 12 i Vulkanie (test rysuje warstwy 200 i 255). Ich tekstury to dwie tablice tekstur (`Renderer::CreateTextureArray`, wszystkie obrazy jednego rozmiaru: `colors`, `normals`), a `tile_sizes` podaje powtarzanie każdej warstwy w metrach. Która warstwa leży gdzie, przychodzi w jednym z dwóch trybów, w obu jako obrazy rozciągnięte na całą mapę wysokości, jeden piksel na punkt mapy:
  - **Wagi** (domyślnie): dwa obrazy wag (`weights`, RGBA = warstwy 0 do 3 i 4 do 7, `kMaxTerrainWeightLayers` = 8) mówią, ile której warstwy leży gdzie, z filtrowaniem między pikselami. Dla co najwyżej ośmiu warstw; to robią `MakeTerrainLayerWeights` i wypieczone patche lądu.
  - **Indeksy warstw**: `layer_indices` trzyma cztery numery warstw na piksel (bajty RGBA8, 0 do 255), a `layer_weights` ile każdej, w tych samych kanałach. Oczekiwane wejście: wagi sumujące się do 255, najsilniejsza pierwsza, nieużyty kanał z wagą 0 (jego numer wtedy nie ma znaczenia, także 255); shader i tak skaluje cztery wagi do sumy 1 (czwarta nie jest brana jako 1 minus pozostałe). Kolor stromizny nie nakłada się w tym trybie: jego mapy mówią też, co leży na stromych miejscach. Działa zawsze, gdy `layer_indices` jest ustawione; `weights` są wtedy pomijane. Dla więcej niż ośmiu warstw albo podłoża zrobionego gdzie indziej jako "numer materiału na punkt". Oba obrazy tworzy się z `is_color = false` i bez mipmap; są czytane bez filtrowania (mieszanie numerów wymyślałoby warstwy). Dla gładkiej granicy shader czyta cztery piksele wokół miejsca, łączy równe warstwy (także gdy sąsiedzi trzymają warstwę w innych kanałach), waży piksele odległością i zostawia cztery najsilniejsze warstwy, więc na piksel teksturowane są najwyżej cztery warstwy, jak przy wagach tam, gdzie spotykają się cztery.
- Teren strumieniowany przyjmuje każdy tryb dla patcha: `Terrain::SetPatch(patch, heights, ground)` z `TerrainPatchGround` (dwa obrazy wag albo indeksy warstw z ich wagami; stare `SetPatch(patch, heights, weights)` dalej działa), przekazywane do `Renderer::SetTerrainPage`. Wszystkie patche jednego terenu używają jednego trybu. Wypieczony ląd trzyma w łatach jedno albo drugie (`LandPatch::layer_indices`, pliki łat w wersji 2), a `TerrainPatchSource` przekazuje je dalej; ląd z mapy wysokości dostaje je od gry ([streaming.md](streaming.md), "Ląd z mapy wysokości"). Dalekie tło zostaje w trybie materiału (`layer_indices` rozciągnięte na cały ląd albo wagi tła lądu).
- Dane warstw (1 / rozmiar powtarzania oraz gdzie przy kamerze stoi bliskie i dalekie powtarzanie) nie siedzą w buforze uniform materiału, tylko w buforze danych (storage buffer) wypełnianym co klatkę, `layer_count` wpisów po 32 bajty na każdy rysowany teren (256 warstw: 8 KB), więc bufor uniform trzyma kilka liczb bez względu na liczbę warstw. Zmierzone 2026-10-27 w forest_scene (medium, wagi, 1920 × 1080, najlepszy z trzech przebiegów po 800 klatek na przemian) przed i po wyjęciu warstw z bufora uniform: start 8,3 i 8,4 ms, las 8,2 i 8,3, brzeg 6,1 i 6,1, tył 8,6 i 8,6, w szumie.
- Koszt, zmierzony na `forest_scene` (medium, 1920 × 1080, GTX 980, lepszy z dwóch przebiegów po 800 klatek; słowo `groundindices` podaje podłoże lądu jako indeksy warstw, cztery najsilniejsze z ośmiu wag): w czterech widokach (start, las, brzeg, tył) wagi 11,8, 12,5, 9,4 i 11,0 ms, indeksy warstw 12,8, 11,2, 7,4 i 10,1 ms, a program wydania 0.1.0 (sprzed wspólnej ścieżki obu trybów w shaderze) 10,6, 11,5, 9,3 i 11,0 ms, zmierzone 2026-10-27 na przemian, w trzech rundach. Różnice idą w obie strony i mieszczą się w szumie, który tego dnia przekraczał 1 ms (ten sam program 0.1.0 dał 2026-10-26 od 6,1 do 8,5 ms); zebranie czterech punktów kosztuje mniej więcej tyle, co osiem odczytów wag, które zastępuje.
- `MakeTerrainLayerWeights(maps, rules, count, seed, weights)` wypełnia obrazy wag z map lądu: `TerrainLayerRule` dla każdej warstwy podaje miękkie zakresy (`TerrainRange`: low, high, fade) nachylenia, wysokości, wilgotności, osadu, skały, przepływu (log10 metrów kwadratowych), odległości od wody i głębokości wody, nazwanych map (`map NAZWA low high fade`, `MapConditions::named`), opcjonalne plamy z szumu (`patch_size`, `patch_cover`) i `strength` (0: tylko tam, gdzie namalowano). Warunki się mnożą, wagi w każdym punkcie są skalowane do sumy 1, a gdzie żadna reguła nie pasuje, leży warstwa 0. Nachylenie, wysokość, odległość od wody i głębokość działają na każdym lądzie (bez żadnej wody odległość to 1000 m, a głębokość 0); warunek na mapie, której ląd nie ma, jest niespełniony.
- Shader (`SampleTerrainLayers` w `poligon/terrain.hlsli`, rysowany przez shader terenu silnika `terrain.material.hlsl`; własny grunt gry: [shaders.md](shaders.md), Ścieżka terenu) czyta każdą warstwę z wagą w pikselu, z bliska i siedem razy większą jak dotąd, i miesza je **wysokością**: każda warstwa stoi tak wysoko, jak jej waga plus jasność jej tekstury w tym miejscu, i widać tylko warstwy w krótkim kroku od najwyższej. Granice wyglądają wtedy jak kamienie wystające z piasku, a nie jak przenikanie. Odczyty tekstur używają gradientów policzonych przed rozgałęzieniami, więc mipmapy są poprawne tam, gdzie warstwy zmieniają się z piksela na piksel.
- Bez tekstur grunt jest biały, bez wag leży warstwa 0; kolor stromych zboczy dalej działa (`steep_start_degrees` 90 go wyłącza, gdy strome miejsca pokrywa warstwa skały).
- Wagi są czytane tylko w najdrobniejszym poziomie; bardzo daleko mogą lekko migotać (TAA ukrywa większość). W `forest_scene` tekstury warstw są wypieczonymi assetami, 2048 × 2048, z kompresją blokową (kolory BC1, mapy normalnych BC5).
- Test: część o warstwach w `tests/world/terrain_render_test.cpp` (wagi; indeksy warstw powyżej 8, punkt z dwóch warstw, gładka granica między warstwami trzymanymi w różnych kanałach), patch z indeksami warstw w `tests/world/terrain_streaming_test.cpp` i część o wagach w `tests/world/terrain_generator_test.cpp`. Przykład: `examples/world/terrain` rysuje ląd drugi raz z 12 warstwami według indeksu.

## Mapa wysokości strumieniowana własnym kodem gry

`LandFromHeightMap` (`poligon/world/land.h`, strona gry) strumieniuje ląd z mapy wysokości trzymanej przez grę, z podłożem każdej łaty (wagi albo indeksy warstw) od gry; nie ma jezior ani map. Szczegóły: [streaming.md](streaming.md). Ląd poziomu z wysokości (wyżej) jest prostszy i ma reguły, mapy i wodę.

## Mapy wysokości

- `HeightMap` to siatka wysokości o tej samej odległości (`spacing`, metry) między sąsiednimi punktami w obu kierunkach. x biegnie wzdłuż wiersza, z od wiersza do wiersza; wiersz 0 to północna krawędź prawdziwych danych, więc północ to -Z, jak wszędzie w silniku.
- `GetHeight(x, z)` miesza cztery punkty wokół miejsca; `GetNormal`, `GetSlopeDegrees` (0 płasko, 45 tak stromo, jak daleko), `GetHeightRange`.
- `MakeNoiseHeightMap(width, depth, spacing, seed, hill_size, hill_height)` robi łagodne wzgórza, takie same dla tych samych argumentów.
- Pliki: `SaveHeightMap` / `LoadHeightMap` używają własnego formatu Poligonu: wiersz tekstu (`poligon-heightmap 1 SZEROKOŚĆ GŁĘBOKOŚĆ ODSTĘP`), a po nim liczby 32-bitowe. Mapa 6000 × 6000 ma 137 MB i wczytuje się w ułamku sekundy.

## Prawdziwe dane wysokościowe

Źródło: Geoportal (GUGiK), numeryczny model terenu z lotniczego skanowania laserowego, jedna wysokość na metr, goły grunt bez drzew i budynków. Geoportal podaje, że dane są bezpłatne i można ich używać w dowolnym celu.

- Usługa (WCS 2.0.1): `https://mapy.geoportal.gov.pl/wss/service/PZGIK/NMT/GRID1/WCS/DigitalTerrainModelFormatTIFF`, warstwa `DTM_PL-KRON86-NH_TIFF`.
- Współrzędne są w polskim układzie EPSG:2180. W zapytaniu `SUBSET=x(...)` to współrzędna **wschodnia**, a `SUBSET=y(...)` **północna**; odwrotnie dostaje się plik pełen zer, bez żadnego błędu.
- `SCALEFACTOR=0.5` zwraca co drugi metr.
- Odpowiedź to TIFF z jedną nieskompresowaną liczbą 32-bitową na piksel. `LoadHeightMapFromTiff` czyta dokładnie to i nic więcej; nie jest ogólnym czytnikiem TIFF.
- Prosić o kawałki najwyżej 3 × 3 km. Jedno zapytanie o 12 × 12 km wróciło z pustą wschodnią połową.
- Kilka punktów wraca jako 0 („brak danych”). `FillMissingHeights` daje im średnią z sąsiadów.

## Narzędzie

```
terrain_tool join WYJŚCIE.heights ODSTĘP KOLUMNY WIERSZE FOLDER PREFIKS    łączy kafle PREFIKS_c<kolumna>_r<wiersz>.tif, łata dziurki
terrain_tool rescale WEJŚCIE.heights WYJŚCIE.heights POZIOMO PIONOWO      prawdziwy teren -> teren gry
terrain_tool preview WEJŚCIE.heights WYJŚCIE.png                          obraz rzeźby terenu, oświetlony z północnego zachodu
terrain_tool info WEJŚCIE.heights                                         rozmiar, zakres wysokości, jak stromy jest teren
terrain_tool generate PODRĘCZNY PODGLĄDY [NAZWA=WARTOŚĆ ...]              generuje (albo wczytuje) teren, zapisuje obrazy jego i map
```

`generate` przyjmuje dowolne ustawienie `TerrainGeneratorSettings` jako NAZWA=WARTOŚĆ (np. `seed=7 size=2048 erosion_steps=100`) i zapisuje `relief.png` (oświetlony z północnego zachodu, jeziora na niebiesko), `detail.png` (środkowe 1024 × 1024 m, piksel na metr), `flow.png`, `moisture.png`, `sediment.png` i `rock.png`. Tak się stroi generator: teren 2 × 2 km zajmuje 20 sekund.

`rescale` z POZIOMO 0.5 skraca wszystkie odległości o połowę i zostawia wysokości: kwadrat 12 km staje się 6 km, a każde zbocze robi się bardziej strome (45 stopni staje się 63). Najniższy punkt trafia na wysokość 0.

## Pierwsza prawdziwa mapa: Batorz

W `poligon-assets/source/terrain/batorz` (poza repozytorium):

- `tiles/`: 16 kafli po 3 × 3 km, wysokość co 2 m, 137 MB, pobrane 2026-10-14. Kwadrat 12 × 12 km wokół 50.861443 N, 22.496135 E (EPSG:2180: wschód 739948 do 751948, północ 332549 do 344549).
- `batorz_real_2m.heights`: połączone kafle, 6000 × 6000 punktów; wysokości 218,8 do 320,7 m; 21 załatanych dziurek.
- `tiles_1m/` i `batorz_6km_1m.heights`: środkowe 6 × 6 km z wysokością co 1 m (4 kafle, 137 MB, pobrane 2026-10-14; 6000 × 6000 punktów, wysokości 226,0 do 316,1 m, bez dziurek). **Tej mapy używa gra, w skali 1:1.**
- `batorz_6km_2m.heights`: ten sam obszar wycięty z danych co 2 m; zapas.
- `batorz_preview.png`: rzeźba terenu: dolina rzeki przez środek i wąwozy lessowe po obu stronach.

Jak stromo jest, z 40000 miejsc:

| | poniżej 10 stopni | 10 do 25 | 25 do 45 | powyżej 45 |
|---|---|---|---|---|
| rzeczywistość | 83,6% | 13,9% | 2,4% | 0,1% |
| ściśnięte do 0,7 | 72,3% | 22,6% | 4,4% | 0,7% |
| ściśnięte do 0,5 | 59,4% | 30,6% | 7,8% | 2,1% |

Chodząca postać wchodzi na zbocza do 50 stopni, więc przy 0,5 około jednej pięćdziesiątej terenu to ściany: zbocza wąwozów.

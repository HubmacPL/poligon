# Shadery gry

Jak gra pisze własne shadery bez powtarzania cieni, wiatru, mgły i przebiegów silnika, w trzech poziomach: (1) **shadery materiałów**, funkcje w zwykłym HLSL, które silnik wbudowuje w każdy przebieg i każdą drogę rysowania; (2) **publiczna biblioteka HLSL** silnika; (3) **własne przebiegi** w ustalonych miejscach klatki. Materiały silnika (zwykłe PBR, liście, trawa, impostory, teren, woda) używają tego samego mechanizmu co materiały gry.

Stan (2026-11-03): **zaprojektowane; w budowie.** Autor przyjął osiem decyzji z końca pliku 2026-11-03. Potrzeby gry, z których wyrósł, to luka 31 portu theHunter Classic (jego `docs/ENGINE_GAPS.md`); w silniku nie ma nazw ani formatów tej gry.

## Pojęcia

- **Shader materiału**: jeden plik gry `.material.hlsl` z najwyżej czterema funkcjami, każdą opcjonalną (`Vertex`, `Surface`, `Light`, `Ambient`), z własnymi parametrami i teksturami.
- **Droga rysowania**: sposób, w jaki geometria trafia na kartę: `mesh` (`DrawMesh`, `DrawModel`), `skinned` (`DrawSkinnedMesh`), `instanced` (`DrawMeshInstances`, więc też `Vegetation` i `GroundCover`), `impostor` (karty impostorów `Vegetation`), `terrain` (`DrawTerrain`), `water` (`DrawWater`).
- **Przebieg**: etap klatki, który rysuje geometrię: `shadow` (kaskady i cienie reflektorów, tylko głębia), `depth` (głębia i wektory ruchu, dla okluzji otoczenia i TAA), `scene` (oświetlenie, z MSAA) albo `scene_after_depth` (oświetlenie po teście głębi; zamiast `scene`, gdy MSAA jest wyłączone), `blend` (materiały mieszane), `bake` (obrazy impostorów).
- **Wariant**: jeden skompilowany shader dla drogi rysowania i przebiegu. **Potok**: potok graficzny SDL GPU z wariantu wierzchołków i wariantu pikseli oraz stałych ustawień przebiegu.
- **Paczka shadera** (`.pshader`): wynik budowania jednego shadera materiału albo przebiegu: wersja kontraktu, to, co znalazła refleksja kompilatora (parametry, tekstury, funkcje, drogi), i wszystkie warianty w DXIL i SPIR-V.

## Poziom 1: shader materiału

```hlsl
// leaves.material.hlsl: liść prześwitujący pod światło, z maską grubości.
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_INSTANCED | MATERIAL_PATH_IMPOSTOR)
#define MATERIAL_HAS_VERTEX
#define MATERIAL_HAS_LIGHT

// Parametry: nazwy, typy i przesunięcia z refleksji kompilatora; wartości domyślne z kMaterialDefaults.
struct MaterialParameters {
    float3 translucency_color;
    float gloss_strength;
};
static const MaterialParameters kMaterialDefaults = {float3(2.9, 3.0, 1.9), 0.1};

struct MaterialVaryings {   // Vertex -> Surface (interpolowane); puste, gdy niepotrzebne
    float sway;
};
struct MaterialCustom {     // Surface -> Light; puste, gdy niepotrzebne
    float thickness;
};

#include "poligon/material.hlsli"

POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, base_color)
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, normal)
POLIGON_MATERIAL_TEXTURE(Texture2D<float>, thickness)

void Vertex(inout VertexState vertex, VertexContext context) {
    vertex.world_offset += WindSway(vertex.object_position, context);   // własny wzór gry
    vertex.varyings.sway = length(vertex.world_offset);
}

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    float4 texel = base_color.Sample(base_color_sampler, input.uv0);
    surface.base_color = texel.rgb * input.color.rgb;
    surface.alpha = texel.a;
    surface.normal = ApplyNormalMap(input, normal.Sample(normal_sampler, input.uv0).xy);
    surface.custom.thickness = thickness.Sample(thickness_sampler, input.uv0);
    return surface;
}

float3 Light(MaterialSurface surface, LightInput light, ShadingContext context) {
    float3 lit = DefaultLight(surface, light, context);
    if (light.kind != LIGHT_KIND_SUN) {
        return lit;
    }
    float through = saturate(dot(surface.normal, light.to_light) * dot(surface.normal, -context.to_camera) * 5.0 - 0.5);
    float3 shine = (1.0 - surface.custom.thickness) * light.color * material.translucency_color * light.shadow;
    return lerp(lit, shine * surface.base_color, through);   // zastępuje człon słońca, nie dodaje się do niego
}
```

```cmake
poligon_add_material_shader(my_game NAME leaves SOURCE shaders/leaves.material.hlsl)
```

```
model trees/aspen
source veg/aspen.gltf
material Leaves
shader leaves
texture thickness from normal channels a format bc4 color 0
parameter translucency_color 2.9 3.0 1.9
```

```cpp
const poligon::MaterialShaderHandle leaves = library.LoadMaterialShader(renderer, "leaves", error);
poligon::Material material;
material.shader = leaves;
material.SetTexture("base_color", color);
material.SetParameter("gloss_strength", 0.2f);   // false i komunikat przy nieznanej nazwie albo złym typie
```

### Plik

- Zwykły HLSL 2021 tak, jak go kompiluje DXC (zasada 7: bez własnego języka). Kolejność jest stała: przełączniki (`#define`), trzy struktury i `kMaterialDefaults`, `#include "poligon/material.hlsli"`, tekstury, funkcje.
- Przełączniki: `MATERIAL_PATHS` (na jakich drogach rysowania materiał jest używany; kompilowane są tylko ich warianty), `MATERIAL_HAS_VERTEX`, `MATERIAL_HAS_LIGHT`, `MATERIAL_HAS_AMBIENT` (funkcje, które materiał definiuje; pozostałe są domyślne silnika), `MATERIAL_BLEND` (mieszany: kompilowany tylko dla przebiegu `blend`), `MATERIAL_READS_SCENE` (mieszany i czyta kolor i głębię sceny za sobą: załamanie, szkło, woda płynąca), `MATERIAL_VERTEX_EXTRA` (czyta dodatkowy strumień wierzchołków, niżej). Budowanie odczytuje przełączniki z powrotem od kompilatora (próbnik, patrz Budowanie), nie z tekstu.
- `MaterialParameters` trzyma własne wartości materiału: `float`, `int`, `uint`, `bool` i ich wektory, `float4x4`; najwyżej 256 bajtów (16 wierszy po cztery liczby) po upakowaniu HLSL. Refleksja daje nazwę, typ i przesunięcie każdego pola, `kMaterialDefaults` wartości domyślne. Materiał bez parametrów zostawia strukturę pustą.
- Tekstury deklaruje `POLIGON_MATERIAL_TEXTURE(TYP, NAZWA)`, jedna linia na teksturę, która deklaruje `NAZWA` i `NAZWA_sampler` (jak `TEXTURE2D` i `SAMPLER` w Unity). Typy: `Texture2D<T>`, `Texture2DArray<T>`, `TextureCube<T>`, `Texture3D<T>` z `T` zmiennoprzecinkowym. Najwyżej **8** na materiał (patrz Wiązania). Makro tylko kładzie deklarację w miejscach, które przydzieliło budowanie; nazwy znajduje refleksja.
- `material.NAZWA` czyta parametr w każdej funkcji.

### Funkcje

Wszystkie cztery są opcjonalne; materiał bez żadnej to zwykły materiał z innymi teksturami.

- `void Vertex(inout VertexState vertex, VertexContext context)`. Działa przed przekształceniem silnika, w każdym przebiegu dróg rysowania, które materiał deklaruje. `VertexState`: `object_position`, `object_normal`, `object_tangent` (ze znakiem w w; zero bez dodatkowego strumienia), `uv0`, `uv1`, `color`, `extra` (dodatkowy strumień), `world_offset` (metry, dodane po przekształceniu, wietrze i deptaniu) i `varyings`. `VertexContext`: `time`, `wind` (kierunek, siła, porywy u stopy rośliny tak, jak liczy je silnik), `instance` (kolumny przekształcenia, stopa, jasność, zanikanie, liczba losowa ze stopy), `draw` (dane samego rysowania, niżej), `camera_position`, `previous` (prawda, gdy silnik liczy położenie z poprzedniej klatki).
- **Wektory ruchu**: w przebiegu `depth` silnik wywołuje `Vertex` drugi raz z kontekstem poprzedniej klatki (poprzedni czas, wiatr, przekształcenie, poza i dane rysowania), więc przesunięta geometria ma poprawny ruch dla TAA. Dlatego `Vertex` może zależeć tylko od swoich argumentów; czytanie tekstury wolno (ta sama tekstura w obu wywołaniach).
- **Jeden przesunięty kształt w każdym przebiegu**: cienie, głębia, scena, mieszanie i pieczenie impostorów wykonują ten sam `Vertex`; pieczenie w spoczynku (`time` 0, bez wiatru, domyślne dane rysowania).
- `MaterialSurface Surface(SurfaceInput input)`. `SurfaceInput`: `uv0`, `uv1`, `color` (kolor z dodatkowego strumienia albo kolor materiału razy jasność instancji), `world_normal`, `world_tangent` (ze strumienia albo liczona na piksel jak dziś, gdy go nie ma), `world_position` (względem kamery, jak rysuje renderer), `absolute_position` (położenie w świecie we float, dla map po świecie: 1 mm na 16 km), `to_camera`, `pixel`, `is_front_face`, `time`, `instance`, `draw`, `varyings`. `MaterialSurface`: `base_color`, `alpha`, `normal`, `metallic`, `roughness`, `occlusion`, `direct_occlusion`, `emission`, `translucent` (prześwit jak cienkie liście), `custom`. `DefaultSurface(input)` wypełnia ją z samego wierzchołka; `Surface` zwykłego materiału jest w bibliotece, więc gra może go wywołać i zmienić jedno pole.
- Wycięcie i zanikanie: silnik odrzuca piksele poniżej `alpha_cutoff` materiału i według zanikania poziomów szczegółów (`KeptByFade`) po `Surface`, w każdym przebiegu. W `shadow` i `depth` liczy się tylko alfa; resztę `Surface` DXC usuwa z tych wariantów.
- `float3 Light(MaterialSurface surface, LightInput light, ShadingContext context)`, wywoływana raz dla słońca i raz dla każdego światła punktowego albo reflektora, które sięga piksela. `LightInput`: `kind` (`LIGHT_KIND_SUN`, `LIGHT_KIND_POINT`, `LIGHT_KIND_SPOT`), `to_light`, `color` (dochodzące, z odległością i stożkiem, **bez cienia**), `shadow` (słońce: kaskady razy cień chmur; reflektor: jego cień; inaczej 1), `distance`. Zwraca światło, które powierzchnia wysyła do kamery, więc może zastąpić człon domyślny. `DefaultLight` to wzór silnika (GGX z częścią rozproszoną, prześwit cienkich liści dla `translucent`, `direct_occlusion`), napisany jako funkcje biblioteki, które gra może wywołać po kawałku.
- `float3 Ambient(MaterialSurface surface, ShadingContext context)`: światło nieba i ziemi z odbiciami mapy światła nieba i mapą zasłonięcia nieba. `DefaultAmbient` to wzór silnika.
- Po nich silnik dodaje `emission` oraz mgłę i mgiełkę oddali (`ApplyDistanceFog`; mgła wolumetryczna przed powierzchniami mieszanymi), chyba że materiał definiuje `MATERIAL_OWN_FOG` i wywołuje je sam.
- **Kolory**: wszystko jest liniowe i w szerokim zakresie, jak obraz sceny. Gra, która liczy światło w wartościach zapisanych sRGB jak starsze gry, czyta swoje tekstury jako dane (`color 0` w liście assetów) i przelicza bibliotecznymi `SrgbToLinear` i `LinearToSrgb` tam, gdzie wymaga tego jej wzór. Trybu gammy w silniku nie ma.

### Dane rysowania i dodatkowy strumień wierzchołków

- **Dane rysowania**: materiał może zadeklarować `struct MaterialDrawData` (najwyżej 512 bajtów) na wartości zmieniane na rysowanie, nie na materiał: położenie łaty trawy i walce, które kładą źdźbła, znacznik trafienia. `DrawMesh`, `DrawSkinnedMesh`, `DrawMeshInstances` biorą je jako opcjonalny argument; `Vegetation` na poziom gatunku, `GroundCover` na warstwę (`SetDrawData`, dla wartości zmienianych co klatkę). Dla wektorów ruchu silnik trzyma dane rysowania z poprzedniej klatki dla rysowania z `object_id` i dla każdej paczki `Vegetation` i `GroundCover`.
- **Dodatkowy strumień wierzchołków** (`MATERIAL_VERTEX_EXTRA`): drugi bufor wierzchołków, `MeshVertexExtra`, 64 bajty na wierzchołek: `color`, `tangent` (znak w w) i dwa wolne `float4`. Modele dostają go z glTF `COLOR_0`, `TANGENT`, `TEXCOORD_2` i `TEXCOORD_3` (Assimp je zachowuje), kod z `MeshData::extra`. Siatka bez strumienia rysowana takim materiałem jest odrzucana z komunikatem, który nazywa obie. Siatki zwykłego materiału nie mają strumienia, więc 40 bajtów `MeshVertex` nie rośnie.

### Warianty i potoki

| Droga rysowania | Warianty wierzchołków | Warianty pikseli (nieprzezroczyste) | Warianty pikseli (mieszane) |
|---|---|---|---|
| mesh, skinned, instanced | po jednym na drogę | `shadow`, `depth`, `scene` albo `scene_after_depth` | `blend` |
| impostor | karta silnika | `scene` albo `scene_after_depth` z `Light` materiału na upieczonych obrazach; `depth` silnika | brak |
| bake (z `impostor`) | ten z instancji | `bake` | brak |
| terrain | wysokości silnika, potem `Vertex` | `shadow`, `depth`, `scene` albo `scene_after_depth` | brak |
| water | ten z siatek | `water` (patrz Teren i woda) | brak |

- Powstaje tylko to, czego renderer może użyć: `scene` z MSAA, `scene_after_depth` bez niego (MSAA ustala się przy tworzeniu renderera). Materiał jest jednostronny albo dwustronny, więc potrzebuje jednego trybu odrzucania ścian; cienie rysuje się bez odrzucania.
- Potoki na materiał nieprzezroczysty: 3 na drogę rysowania, plus 1 na pieczenie i 1 na impostory. Liście z przykładu (mesh, instanced, impostor): 8 potoków. Mieszany: 1 na drogę. Zwykły materiał zachowuje oba tryby odrzucania i swoje przełączniki w czasie działania (mapa normalnych, ORM, mapa okluzji, `normal_up`, `occlusion_direct`, cienkie liście), jak dziś, więc liczba potoków silnika nie rośnie: dziś około 60 na starcie, do zmierzenia z nowym kodem w `forest_scene` i w przykładzie.
- **Potoki powstają przy wczytaniu shadera** (`Renderer::CreateMaterialShader`, wołane przez `AssetLibrary::LoadMaterialShader` i przed wysłaniem pierwszego modelu, który nazywa shader), w głównym wątku; nigdy przy pierwszym rysowaniu. Czas liczy `FrameStats`, a drukują `forest_scene` i przykład.
- Obrazy impostorów: kolor z pokryciem, normalne z okluzją, jak dziś, plus trzeci obraz (RGBA8), gdy `MaterialCustom` ma pola oznaczone do pieczenia (*decyzja 6*), tak że `Light` działa na impostorach jak na siatce.

## Wiązania

SDL GPU daje etapowi 16 tekstur z samplerami, 8 tekstur do odczytu (storage), 8 buforów storage i 4 bufory stałych (`MAX_TEXTURE_SAMPLERS_PER_STAGE` i pozostałe w `SDL_sysgpu.h` SDL, wydanie 3.4; sprawdzone u źródła 2026-11-03). GTX 980 pozwala na więcej na obu backendach, więc granicą są liczby SDL (poziom wiązań zasobów Direct3D 12 tej karty: tier 2, z pamięci, do sprawdzenia; nie wiąże SDL). Dziś oświetlający shader pikseli używa 11 tekstur (13 w przebiegu mieszania), 4 buforów stałych i 1 bufora storage.

Shader pikseli wariantu z oświetleniem, w kolejności SDL (najpierw tekstury z samplerami, potem tekstury storage, potem bufory storage; SDL numeruje każdy rodzaj od 0, a na Vulkanie storage idą po samplerach w zestawie 2):

| Miejsca | Co |
|---|---|
| tekstury 0 do 7 | własne materiału, w kolejności przydzielonej przy budowaniu (nieużyte dostają atrapę); z `MATERIAL_READS_SCENE` miejsce 7 to kolor sceny za powierzchnią |
| tekstury 8 do 13 | klatki: kaskady cieni słońca (porównanie), cienie reflektorów (porównanie), mapa światła nieba (sześcian z poziomami), cień chmur, zasłonięcie nieba, okluzja otoczenia z ekranu |
| tekstury 14 i 15 | przebiegu: `blend` obraz mgły wolumetrycznej i głębia sceny; impostory ich dwa upieczone obrazy |
| bufor storage 0 | światła punktowe i reflektory z kafelkami |
| bufory stałych 0 do 3 | klatka (z wartościami przebiegu mieszania, przeniesionymi tam z ich własnego bufora), materiał (część silnika, potem `MaterialParameters`), dane rysowania, światła |

- **8 tekstur materiału** w każdym wariancie (8 + 6 + 2 = 16), **7 z `MATERIAL_READS_SCENE`**, której ostatnie miejsce zajmuje scena za powierzchnią. Osiem to najwięcej, o ile prosi gra, i tyle miejsc ma jej format modelu; jej pękająca szyba (7 tekstur plus scena za nią) mieści się dokładnie. Materiał, który potrzebuje więcej, używa `Texture2DArray` (jedno miejsce, dowolnie wiele warstw jednego rozmiaru i formatu).
- Okluzja otoczenia miała przejść do tekstury storage, żeby ósme miejsce zostało dla materiałów z załamaniem (decyzja 4). SDL GPU nie pozwala, by tekstura była naraz próbkowana i czytana jako storage (asercja w `SDL_CreateGPUTexture`, sprawdzone 2026-11-03), a inne shadery silnika próbkują ten sam obraz; zostaje więc zwykłą teksturą w miejscach klatki, czyli wariantem zapasowym z tej sekcji.
- Cienie, mapa światła nieba i obraz mgły potrzebują filtrowania albo porównania, więc zostają teksturami z samplerami; zasoby klatki o różnych rozmiarach i formatach nie zmieszczą się w jednej tablicy.
- Shader wierzchołków: tekstury 0 do 3 tekstury wierzchołków materiału, 4 mapa deptania, 5 wysokości terenu (droga terenu); bufor storage 0 macierze instancji albo stawów; bufory stałych 0 klatka, 1 obiekt, 2 materiał, 3 dane rysowania.
- **Sterty deskryptorów SDL i nasze łatki** (`ports/sdl3`, [rendering.md](rendering.md), Backend): SDL kopiuje całą tabelę tekstur potoku przy każdej zmianie materiału, choćby związano mniej miejsc, więc tabela 16 widoków kosztuje 16 widoków tam, gdzie dzisiejsza 11: sterta widoków (65536) zmienia się wtedy po około 4100 zmianach materiału na jednym buforze poleceń zamiast 5950. Zmiana sterty jest poprawna dzięki pierwszej łatce (sterty zmieniają się, zanim rysowanie cokolwiek zapisze), tylko wolniejsza; zmian materiału w klatce jest dużo mniej (`forest_scene` najwyżej kilkaset). Druga łatka zapisuje tabelę samplerów tylko przy zmianie obiektu samplera; wszystkie tekstury materiałów mają jeden sampler, więc samplerów nie przybywa. Sprawdzą to znowu `descriptor_heap_test` i `many_materials_test` z nowym układem.

## Poziom 2: biblioteka HLSL

Instalowana z silnikiem (`include/poligon/shaders/poligon/*.hlsli`, na ścieżce dołączania `poligon_add_material_shader`), z wersją kontraktu. Funkcje biorą wartości, nigdy wiązań; wiązania, układy buforów stałych i bufor świateł zostają prywatne (`engine/src/render/shaders/internal`).

| Nagłówek | Co |
|---|---|
| `poligon/material.hlsli` | struktury kontraktu, `POLIGON_MATERIAL_TEXTURE`, `DefaultSurface`, `StandardSurface`, `DefaultLight`, `DefaultAmbient`, `ApplyNormalMap` |
| `poligon/frame.hlsli` | wartości klatki przez funkcje: kamera, jej poprzednie macierze i przesunięcie (jitter), kierunek i kolor słońca, czas, wiatr, rozmiar wewnętrzny i wyjściowy |
| `poligon/brdf.hlsli` | `SurfaceReflection` (GGX), `EnvironmentBrdf`, człon cienkich liści |
| `poligon/shadows.hlsli` | `SunVisibility`, `SpotShadow`, `CloudShadow` |
| `poligon/sky_light.hlsli` | `SkyIrradiance`, `SkyRadiance`, `SkyVisibility`, `HorizonSky` |
| `poligon/fog.hlsli` | `ApplyDistanceFog`, `ApplyAerialPerspective`, mgła wolumetryczna przed powierzchnią mieszaną |
| `poligon/atmosphere.hlsli`, `poligon/clouds.hlsli` | model nieba i chmury, dla przebiegów |
| `poligon/wind.hlsli` | `ApplyWind`, `WindGust` (wiatr silnika jako funkcje) |
| `poligon/normals.hlsli`, `poligon/depth.hlsli`, `poligon/color.hlsli`, `poligon/noise.hlsli` | mapa normalnych i układ styczny, głębia na położenie i normalne z głębi, sRGB i luminancja, `InterleavedGradientNoise`, skróty (hash), `KeptByFade` |

## Poziom 3: własne przebiegi

```cpp
poligon::RenderPassDesc desc;
desc.point = poligon::RenderPassPoint::AfterOpaque;
desc.shader = library.LoadPassShader("forest_fins", error);
desc.targets = {{"fins_color", poligon::TextureFormat::Rgba16Float, 0.5f}};   // własny, na widok, pół rozmiaru wewnętrznego
const poligon::RenderPassHandle fins = renderer.CreateRenderPass(desc);       // tu powstają potoki
// co klatkę, między BeginFrame a EndFrame:
renderer.DrawRenderPass(fins, poligon::FullscreenTriangle{}, &uniforms, sizeof(uniforms));
```

- Shader przebiegu to para wierzchołki i piksele albo shader obliczeniowy (`poligon_add_render_pass_shader`), z teksturami deklarowanymi jak w materiałach. Nazwę zasobu klatki wiąże silnik; pozostałe to własne cele przebiegu albo tekstury, które gra ustawia po nazwie.
- Co rysuje: trójkąt na cały ekran, siatkę z instancjami albo wywołanie obliczeń; ma własny bufor stałych i własne cele i bufory, trzymane na widok (okno i każdy cel renderowania), więc działają historie.
- `DrawRenderPass` dodaje uruchomienie w tej klatce, jak `DrawMesh`; przebiegi jednego punktu idą w kolejności wywołań.

| Punkt | Gdzie | Rozdzielczość | Zasoby klatki do odczytu |
|---|---|---|---|
| `AfterOpaque` | po scenie, pasach na terenie i dekalach, przed wodą | wewnętrzna, z przesunięciem | głębia, kolor sceny (kopia), ruch, okluzja otoczenia, cienie, cień chmur, zasłonięcie nieba, mapa światła nieba |
| `AfterWater` | po wodzie, przed chmurami i mgłą | wewnętrzna | to samo, z wodą w głębi i kolorze |
| `BeforeBlend` | po mgle, przed materiałami mieszanymi | wewnętrzna | to samo, obraz mgły |
| `AfterBlend` | po materiałach mieszanych, przed TAA | wewnętrzna | to samo |
| `BeforeToneMapping` | po TAA, cząsteczkach i bloomie | wyjściowa | kolor po TAA, głębia (powiększona), ekspozycja |
| `AfterToneMapping` | po tone mappingu i korekcji kolorów, przed nakładką 2D | wyjściowa | obraz do wyświetlenia |
| `AfterOverlay` | po nakładce 2D, przed oknami debugowania | wyjściowa | obraz do wyświetlenia |

- Punkty przed TAA działają w rozmiarze wewnętrznym (`render_scale`), z przesuniętą kamerą; stałe klatki dają przesunięcie, poprzednie macierze i oba rozmiary, więc przebieg, który tam zapisuje kolor albo głębię, jest wygładzany z resztą. Późniejsze punkty działają w rozmiarze wyjściowym.
- Z celami renderowania (`CreateRenderTarget`) przebiegi działają w klatce celu tak jak w klatce okna, na zasobach celu.
- Co punkt może zapisać: kolor sceny, własne cele i głębię w `AfterOpaque` (przebieg, który dodaje geometrię; geometria, która ma rzucać cień, jest raczej materiałem na siatce).

## Teren i woda

- **Teren** dostaje ten sam mechanizm, jako drogę rysowania `terrain`: najpierw część wierzchołków silnika (wysokości z obrazu, łaty, fartuchy), potem `Vertex` materiału. Mieszanie warstw silnika staje się funkcją biblioteki, `SampleTerrainLayers(input)`, która zwraca zmieszaną powierzchnię warstw; wbudowany materiał terenu to `Surface`, który ją wywołuje. Materiał terenu gry też ją wywołuje i zmienia wynik: śnieg na zmieszanym podłożu według części zwróconej w górę i masek położonych po świecie, mokra ziemia z mapy. `Surface` na warstwę odrzuciłem: przy czterech warstwach na piksel działałby cztery razy, a każdy punkt zaczepienia potrzebowałby tekstur warstw we własnych miejscach.
- **Woda** też, jako droga rysowania `water` w swoim miejscu klatki (po scenie, czyta kopie koloru i głębi sceny, zapisuje głębię, jak dziś). Woda silnika staje się wbudowanym materiałem na niej; jej fale, załamanie, pochłanianie, odbicia z ekranu i wygaszanie przy brzegu stają się funkcjami biblioteki (`poligon/water.hlsli`), więc morze albo rzeka gry to materiał, który wywołuje je we własnej kolejności. `DrawWater` zostaje jako wywołanie dla wbudowanej. Woda płynąca na siatkach to materiał mieszany z `MATERIAL_READS_SCENE` na drodze `mesh` albo materiał wody na siatce, jak pasuje.

## Lista assetów i tekstury

- `shader NAZWA` (osobny asset, źródłem jest zbudowany `.pshader`) jest gotowany do folderu albo archiwum; blok `material NAZWA_MATERIAŁU` modelu wskazuje go przez `shader NAZWA`, ustawia `parameter NAZWA WARTOŚCI` i `texture NAZWA ...`. Cooker czyta refleksję z paczki: nazwa, której shader nie ma, zła liczba albo typ wartości, miejsce na teksturę złego rodzaju (2D zamiast tablicy) to błąd z numerem linii; program wczytujący sprawdza to samo z paczką przy wczytaniu.
- Tekstury materiału są brane po nazwie: obrazy glTF trafiają do standardowych nazw (`base_color`, `normal`, `orm`, `emissive`, `occlusion`), gdy shader je ma; każde inne miejsce ustawia lista z pliku obrazu albo z obrazu modelu (`from normal`, `from base_color`...).
- **Kanały** (dla każdej tekstury, nie tylko modeli): `channels` wybiera dla czerwonego, zielonego, niebieskiego i alfy wyniku kanał źródła (`r g b a`) albo `0`/`1`; `format` kompresuje wynik: `bc1` (rgb), `bc3` (rgb i alfa), `bc4` (jeden kanał), `bc5` (dwa kanały), `rgba8`. Tak alfa mapy normalnych, dziś gubiona w BC5, staje się osobną teksturą: `texture thickness from normal channels a format bc4 color 0`. `color` mówi, czy wartości są kolorami sRGB. Z jednego obrazu może powstać kilka tekstur; każdą gotuje się i dzieli jak inne (`shared_textures`, z kanałami w skrócie nazwy).
- BC7 (lepsza jakość koloru z alfą) wymagałby nowej biblioteki (stb_dxt nie ma BC7); nie planuję.

## Budowanie

- Shadery kompiluje się **tylko przy budowaniu gry**: DXC do DXIL i SPIR-V, jak dziś shadery silnika. Bez kompilatora w czasie działania; `dxcompiler.dll` nie jest dołączany do gry.
- `poligon_shader_tool`, nasz program budowany z silnikiem (strona narzędzi), robi jeden shader:
  1. kompiluje **próbnik** materiału: przełączniki i `kMaterialDefaults` zapisane do bufora wyjścia shadera obliczeniowego; DXC zwija je do stałych, które narzędzie czyta z SPIR-V (sprawdzone 2026-11-03: `float3(2.89, 3.06, 1.9125)` dochodzi jako trzy dokładne wzory bitów). Tak znajdują się wartości domyślne, bo DXC bez słowa gubi inicjalizatory pól bufora stałych (sprawdzone: nie ma ich ani w DXIL, ani w jego refleksji);
  2. czyta nazwy, typy, przesunięcia i kolejność tekstur z refleksji DXIL (`IDxcUtils::CreateReflection`, `ID3D12ShaderReflection`, z `dxcompiler.dll`, który i tak kompiluje);
  3. pisze plik wejściowy każdego wariantu (wstęp silnika z przydzielonymi numerami wiązań, `#include` pliku gry, `main` silnika) i kompiluje każdy do DXIL i SPIR-V;
  4. sprawdza liczby każdego wariantu z tym, co silnik poda SDL, i zapisuje `.pshader` oraz plik zależności (DXC `-MF`), więc zmiana dowolnego dołączanego pliku go przebudowuje.
- **Błędy**: komunikaty DXC wskazują plik i linię gry (sprawdzone: błąd w dołączonym pliku jest zgłaszany jako `leaves.material.hlsl:6:15`). Błąd, który DXC zgłasza w pliku wygenerowanym (funkcja o złej sygnaturze), narzędzie przepisuje na słowa kontraktu z uwagą DXC wskazującą linię gry; test kompiluje zepsute shadery i sprawdza miejsce.
- Własne shadery silnika idą przez to samo narzędzie i są wbudowane w bibliotekę jak dziś (tablice bajtów), więc silnik dalej nie szuka plików shaderów w czasie działania; paczki gry są assetami.
- **Paczka deweloperska** (`poligon-dev`) dostaje `poligon_shader_tool`, DXC (`dxc.exe`, `dxcompiler.dll`, `dxil.dll`), nagłówki biblioteki i obie funkcje CMake, więc gra budowana z paczki kompiluje swoje shadery bez vcpkg. `dxil.dll` jest na własnej licencji Microsoftu (`LICENSE-MS.txt` wydań DXC), nie NCSA: do przeczytania, zanim trafi do paczki (*decyzja 8*).
- **Przeładowanie na żywo** przyjdzie później i nic go nie blokuje: paczka to plik wczytywany w czasie działania, a potoki powstają z niej, więc przeładowanie to zbudowanie jej od nowa, wczytanie i odtworzenie jej potoków między klatkami.

## Co sprawdziłem przed wyborem (2026-11-03)

- **SDL_shadercross** (github.com/libsdl-org/SDL_shadercross, licencja zlib; potrzebuje SPIRV-Cross, Apache 2.0 z pamięci, i DXC): jego refleksja (`SDL_ShaderCross_ReflectGraphicsSPIRV`) czyta SPIR-V i daje tylko liczby, których potrzebuje SDL (samplery, tekstury storage, bufory storage, bufory stałych), oraz nazwy wejść i wyjść wierzchołków; bez nazw tekstur i pól buforów stałych, bez wartości domyślnych. Jego droga HLSL do DXIL idzie przez SPIR-V i SPIRV-Cross, a silnik kompiluje DXIL wprost. Dodałby bibliotekę i dał mniej, niż daje już DXC, więc go nie używam; jego liczby narzędzie sprawdza samo.
- **DXC** (narzędzie budowania `directx-dxc`, które mamy, wersja 1.9.2602): refleksja DXIL daje nazwę, typ i przesunięcie każdego pola bufora stałych oraz nazwę, rodzaj i rejestr każdej tekstury (widać w `dxc -dumpbin`); tekstury zadeklarowane bez rejestru dostają numery w kolejności deklaracji (`-auto-binding-space 2`), i tak budowanie poznaje kolejność materiału; `-MF` zapisuje plik zależności; błędy w dołączonym pliku podają ten plik i linię. SPIR-V dla układu SDL potrzebuje `[[vk::combinedImageSampler]]` na teksturze i jej samplerze, a DXC nie ma przełącznika, który połączyłby je sam (stąd decyzja 1). Inicjalizatory pól buforów stałych znikają bez ostrzeżenia (stąd próbnik).

## Wersja kontraktu

`POLIGON_SHADER_CONTRACT_VERSION` (na początku 1) jest w `poligon/material.hlsli` i w każdej paczce. Paczka innej wersji głównej jest odrzucana przy wczytaniu z komunikatem, który ją nazywa i podaje obie wersje; wersja poboczna tylko dodaje (nowe pola na końcu struktury, nowe funkcje, nowe punkty). Stabilne API: nazwy i sygnatury funkcji powyżej, pola struktur, przełączniki, `POLIGON_MATERIAL_TEXTURE`, limity (8 tekstur, 256 bajtów parametrów, 512 danych rysowania, 64 bajty dodatkowego strumienia), drogi rysowania i punkty przebiegów. Poza nim: numery miejsc, układy buforów, kolejność przebiegów klatki poza punktami.

## Materiały wbudowane na tym samym mechanizmie

Zwykły materiał (PBR, wycięcie, mieszanie, `normal_up`, `occlusion_direct`, mapa okluzji na `uv1`, emisja, cienkie liście), rysowanie i pieczenie impostorów, teren i woda stają się paczkami silnika na tym kontrakcie. Warunek: `forest_scene` i każdy test obrazu dają te same obrazy (co do bitu albo w progach z wyjaśnieniem każdej różnicy), a medium w czterech widokach mieści się w szumie.

## Limity

| Co | Limit | Dlaczego |
|---|---|---|
| tekstury materiału | 8 (tablica liczy się jako jedna) | 16 miejsc SDL bez miejsc klatki i przebiegu |
| parametry | 256 bajtów | wiersz bufora stałych materiału na rysowanie zostaje mały |
| dane rysowania | 512 bajtów | 10 walców i łata to 192 |
| dodatkowy strumień wierzchołków | 64 bajty na wierzchołek | kolor, styczna, 8 liczb |
| tekstury wierzchołków | 4 | pozostałe zajmują mapa deptania i wysokości terenu |
| punkty przebiegów | 7 | tabela wyżej |

## Testy i przykłady (planowane)

Każdy na obu backendach, w stylu [building.md](building.md) (małe obrazy, jeden renderer na test): `Vertex` z cieniami i wektorami ruchu przesuniętej geometrii; `Surface` z teksturami i parametrami z listy assetów; `Light` ze zmienionym wzorem domyślnym; każda droga rysowania (mesh, instanced, skinned, `Vegetation` z poziomami i impostorem upieczonym przez shader, `GroundCover`); mieszanie; każdy punkt przebiegu własnego; cel renderowania; shader, który się nie kompiluje, z poprawnym miejscem błędu. Przykłady: `examples/render/material_shader`, `examples/render/custom_pass`.

## Decyzje

Przyjęte przez autora 2026-11-03; każda jest oznaczona w tekście wyżej.

1. Tekstury deklaruje jedno makro, `POLIGON_MATERIAL_TEXTURE(TYP, NAZWA)`, bo SPIR-V dla SDL wymaga pary tekstura i sampler w jednym wiązaniu, a DXC nie połączy ich bez atrybutów.
2. Wartości domyślne parametrów w `static const MaterialParameters kMaterialDefaults`, czytane przez kompilację próbnika.
3. Własne narzędzie budowania na refleksji DXC; SDL_shadercross nie jest używany.
4. 8 tekstur materiału; okluzja otoczenia jako tekstura storage. (W SDL GPU niemożliwe, patrz Wiązania: obowiązuje wariant zapasowy, 7 tekstur dla `MATERIAL_READS_SCENE`.)
5. Teren i woda na tym samym mechanizmie (drogi rysowania `terrain` i `water`).
6. `Light` materiału na impostorach, z najwyżej czterema własnymi wartościami w trzecim obrazie.
7. Dodatkowy strumień wierzchołków o stałym układzie (64 bajty) zamiast atrybutów definiowanych dowolnie przez materiał.
8. DXC z `dxil.dll` w `poligon-dev`, po przeczytaniu jego licencji.

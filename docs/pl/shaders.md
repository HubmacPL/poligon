# Shadery gry

Jak gra pisze własne shadery bez powtarzania cieni, wiatru, mgły i przebiegów silnika, na trzech poziomach: (1) **shadery materiałów**, funkcje w zwykłym HLSL, które silnik wbudowuje w każdy przebieg i każdą ścieżkę rysowania; (2) **publiczna biblioteka HLSL** silnika; (3) **własne przebiegi** w stałych punktach klatki. Standardowy materiał silnika i impostory używają tego samego mechanizmu co gra.

Stan (2026-11-04): **zbudowane**, razem ze ścieżkami terenu i wody, własnymi wartościami na impostorach i wartościami w czasie gry (luka 32 portu) oraz impostorami oświetlonymi jak ich siatki (luka 34). Autor przyjął osiem decyzji z końca dokumentu 2026-11-03. Potrzeby gry, które go ukształtowały, to luka 31 portu theHunter Classic (jego `docs/ENGINE_GAPS.md`); w silniku nie ma nazw ani formatów tamtej gry. Przykłady: `examples/render/material_shader` (liście prześwietlone od tyłu), `examples/render/custom_pass` (impuls światła liczony z głębi sceny), `examples/world/ground_shader` (mokry grunt i mętna woda).

## Pojęcia

- **Shader materiału**: jeden plik gry `.material.hlsl` z czterema opcjonalnymi funkcjami (`Vertex`, `Surface`, `Light`, `Ambient`), własnymi parametrami i teksturami.
- **Ścieżka rysowania**: sposób, w jaki geometria trafia na kartę: `mesh` (`DrawMesh`, `DrawModel`), `skinned` (`DrawSkinnedMesh`), `instanced` (`DrawMeshInstances`, więc też `Vegetation` i `GroundCover`), `impostor` (karty impostorów `Vegetation`, `DrawImpostorInstances`), `terrain` (`DrawTerrain`, więc też `Terrain`), `water` (`DrawWater`).
- **Przebieg**: etap klatki rysujący geometrię: `shadow` (kaskady i cienie świateł punktowych, tylko głębia), `depth` (głębia i wektory ruchu), `scene` (oświetlona, z MSAA) albo `scene_after_depth` (oświetlona, najpierw test głębi; zamiast `scene` bez MSAA), `blend` (materiały mieszane), `bake` (obrazy impostorów).
- **Wariant**: jeden skompilowany shader dla ścieżki rysowania i przebiegu. **Potok** (pipeline): potok graficzny SDL GPU z wariantu wierzchołków i fragmentów ze stałym stanem przebiegu.
- **Paczka shadera** (`.pshader`, `poligon/render/shader_package.h`): wynik budowania jednego shadera materiału lub przebiegu: wersja kontraktu, to, co znalazła refleksja (parametry, dane rysowania, tekstury, przełączniki, ścieżki), i każdy wariant w DXIL i SPIR-V.

## Poziom 1: shader materiału

```hlsl
// leaves.material.hlsl (examples/render/material_shader): liście prześwietlone od tyłu.
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_INSTANCED | MATERIAL_PATH_IMPOSTOR)
#define MATERIAL_HAS_VERTEX
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_LIGHT
#define MATERIAL_HAS_PARAMETERS
#define MATERIAL_HAS_CUSTOM

struct MaterialParameters {      // nazwy, typy i przesunięcia z refleksji
    float3 translucency_color;
    float sway;
};
static const MaterialParameters kMaterialDefaults = {float3(1.6, 1.7, 1.1), 0.05};
struct MaterialCustom {          // Surface -> Light
    float thickness;
};

#include "poligon/material.hlsli"

POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, base_color)
POLIGON_MATERIAL_TEXTURE(Texture2D<float>, thickness)

void Vertex(inout VertexState vertex, VertexContext context) {
    vertex.world_offset.y += sin(context.time + context.origin.x) * material.sway * context.wind.z;
}

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    float4 texel = base_color.Sample(base_color_sampler, input.uv0);
    surface.base_color = texel.rgb * input.color.rgb;
    surface.alpha = texel.a * input.color.a;
    surface.custom.thickness = thickness.Sample(thickness_sampler, input.uv0);
    return surface;
}

float3 Light(MaterialSurface surface, LightInput light, ShadingContext context) {
    float3 lit = DefaultLight(surface, light, context);
    if (light.kind != LIGHT_KIND_SUN) {
        return lit;
    }
    float through = saturate(5.0 * dot(surface.normal, light.to_light) * dot(surface.normal, -context.to_camera) - 0.5);
    float3 shine = (1.0 - surface.custom.thickness) * light.color * material.translucency_color * light.shadow;
    return lerp(lit, shine * surface.base_color, through);   // zastępuje człon słońca
}
```

```cmake
poligon_add_material_shader(my_game NAME leaves SOURCE shaders/leaves.material.hlsl)   # -> bin/shaders/leaves.pshader
```

```cpp
poligon::ShaderPackage package;
poligon::LoadShaderPackage("shaders/leaves.pshader", package, error);
const poligon::MaterialShaderHandle leaves = renderer.CreateMaterialShader(package, error);   // wszystkie potoki teraz
poligon::Material material;
material.SetShader(leaves);                          // wartości domyślne paczki
material.SetTexture("base_color", color);
material.SetParameter("sway", 0.03f, &error);        // false i komunikat dla nieznanej nazwy albo złego typu
```

### Plik

- Zwykły HLSL 2021, jak kompiluje go DXC (reguła 7: żadnego własnego języka). Kolejność: przełączniki (`#define`), struktury i wartości domyślne, `#include "poligon/material.hlsli"`, tekstury, funkcje.
- Przełączniki: `MATERIAL_PATHS` (ścieżki do skompilowania; domyślnie `MATERIAL_PATH_MESH`); `MATERIAL_HAS_VERTEX`, `MATERIAL_HAS_SURFACE`, `MATERIAL_HAS_LIGHT`, `MATERIAL_HAS_AMBIENT` (funkcje, które definiuje; pozostałe są silnika); `MATERIAL_HAS_PARAMETERS`, `MATERIAL_HAS_DRAW_DATA`, `MATERIAL_HAS_VARYINGS`, `MATERIAL_HAS_CUSTOM` (struktury, które definiuje: `MaterialParameters` z `kMaterialDefaults`, `MaterialDrawData` z `kDrawDataDefaults`, `MaterialVaryings`, `MaterialCustom`; pozostałe są puste); `MATERIAL_BLEND` (zawsze mieszany: tylko przebieg `blend`); `MATERIAL_BLEND_OPTIONAL` (pełny, wycinany albo mieszany, jak powie `Material` przy rysowaniu; bez tego materiał shadera z `BlendMode::Blend` jest błędem krytycznym przy rysowaniu, a `Renderer::FindMaterialProblem` mówi o tym wcześniej: materiał z pliku jest wtedy rysowany jako nieprzezroczysty, z komunikatem); `MATERIAL_READS_SCENE` (mieszany i czyta scenę za sobą: `SceneColor(uv)`, `SceneDepth(pixel)`, `SceneSize()`); `MATERIAL_VERTEX_EXTRA` (czyta dodatkowy strumień wierzchołków); `MATERIAL_OWN_FOG` (materiał sam nakłada mgłę); `MATERIAL_HAS_WATER` (definiuje `Water`, ścieżka wody). Budowanie odczytuje przełączniki z kompilatora (sonda), nie z tekstu.
- `MaterialParameters`: `float`, `int`, `uint` i ich wektory, `float4x4`, tablice z nich; najwyżej 256 bajtów po upakowaniu HLSL. `material.NAZWA` czyta parametr w każdej funkcji.
- Tekstury: `POLIGON_MATERIAL_TEXTURE(TYP, NAZWA)` deklaruje `NAZWA` i `NAZWA_sampler`; `POLIGON_MATERIAL_VERTEX_TEXTURE` teksturę czytaną przez etap wierzchołków. Typy `Texture2D<T>`, `Texture2DArray<T>`, `TextureCube<T>`, `Texture3D<T>`. Najwyżej 8 tekstur fragmentów (7 z `MATERIAL_READS_SCENE`) i 4 wierzchołków. Wszystkie dzielą sampler materiału (powtarzanie, anizotropia).
- Nazwy zajęte przez silnik: wszystko, co zaczyna się od `poligon_` albo `Poligon`, oraz prywatne nazwy klatki z `poligon_internal/frame_resources.hlsli` (`light_direction`, `shadow_texture`, `camera_position` i reszta), a na ścieżkach terenu i wody nazwy zaczynające się od `terrain_` i `water_` (`poligon_internal/terrain_bindings.hlsli`, `water_bindings.hlsli`, `material_bindings.hlsli`). Materiał deklarujący którąś nie kompiluje się, z komunikatem DXC o ponownej definicji.

### Funkcje

Wszystkie cztery są opcjonalne; materiał bez żadnej to materiał standardowy z innymi teksturami.

- `void Vertex(inout VertexState vertex, VertexContext context)`: przed transformacją silnika, w każdym przebiegu ścieżek materiału. `VertexState`: `object_position`, `object_normal`, `object_tangent` (znak w w; zero bez dodatkowego strumienia), `uv0`, `uv1`, `color`, `extra0`, `extra1`, `world_offset` (metry, dodane po transformacji, wietrze i deptaniu), `varyings`. `VertexContext`: `time`, `wind` (tak, jak przyjmuje go `ApplyWind`), `wind_response` (zginanie i drżenie z `Material`), `noise_shift`, `instance` (stopa, jasność, zanikanie, liczba losowa), `axis_x`, `axis_y`, `axis_z`, `origin` (transformacja względem kamery), `draw`, `previous`.
- **Wektory ruchu**: przebieg głębi wywołuje `Vertex` drugi raz z czasem, wiatrem i danymi rysowania poprzedniej klatki (`previous` prawda), więc przesunięta geometria porusza się pod TAA poprawnie. `Vertex` może zależeć tylko od swoich argumentów.
- **Jeden kształt w każdym przebiegu**: cienie, głębia, scena, mieszanie i wypiekanie impostorów wołają ten sam `Vertex`; w wariancie wypiekania zdefiniowane jest `POLIGON_BAKING`.
- `MaterialSurface Surface(SurfaceInput input)`: `SurfaceInput` ma `uv0` (razy `uv_scale`), `uv1`, `color` (kolor materiału razy jasność instancji, razy kolor dodatkowego strumienia), `world_normal`, `world_tangent`, `world_position` (względem kamery), `absolute_position` (w świecie, we floatach), `to_camera`, `pixel`, `is_front_face`, `time`, `instance`, `draw`, `varyings`. `MaterialSurface`: `base_color`, `alpha`, `normal`, `geometric_normal`, `metallic`, `roughness`, `occlusion`, `direct_occlusion`, `emission`, `translucent`, `normal_variance` (rzeźba drobniejsza niż piksel jako wariancja nachyleń; ukryte fale ścieżki wody; gdzie indziej 0), `custom`. `DefaultSurface` wypełnia ją z wierzchołka; `ApplyNormalMap` nakłada mapę normalnych (styczne ze strumienia albo wyliczone na piksel).
- Po `Surface` silnik wycina poniżej `alpha_cutoff` materiału i według zanikania poziomów szczegółów, w każdym przebiegu; w `shadow` i `depth` liczy się tylko alfa, a resztę DXC usuwa.
- `float3 Light(MaterialSurface surface, LightInput light, ShadingContext context)`: raz dla słońca i raz dla każdego światła punktowego lub reflektora, które sięga piksela. `LightInput`: `kind`, `to_light`, `color` (docierające, bez cienia), `specular_color` (to samo światło, jakie dostają odblaski: `DirectionalLight::specular_color` słońca, gdy je ma, inaczej `color`; kontrakt 1.2), `shadow`, `distance`. Zwraca światło wysłane do kamery, więc zastępuje domyślny człon. `DefaultLight`, `DefaultLightReflection`, `ThinLeafLight` to funkcje silnika, do wywołania po kawałku.
- `float3 Ambient(MaterialSurface surface, ShadingContext context)`: światło nieba i ziemi z mapą światła nieba i mapą zasłonięcia nieba; `DefaultAmbient` i `DefaultAmbientParts` to funkcje silnika. `HemisphereAmbient(surface, context, sky_color, ground_color)` to światło otoczenia z dwóch kolorów podanych przez materiał (nieba z góry, ziemi z dołu, udział nieba ścięty mapą zasłonięcia nieba), niezależnie od modelu nieba i mapy światła nieba: z kolorami jako parametrami, które gra zmienia w każdej klatce (`Renderer::SetMaterialShaderParameter`), daje terenowi i trawie półkulę starszej gry (przykład `examples/render/sun_light`).
- Potem silnik dodaje `emission`, mgłę odległości i zamglenie, chyba że jest `MATERIAL_OWN_FOG`.
- **Kolory** są liniowe i o szerokim zakresie. Gra oświetlająca zapisane wartości sRGB czyta swoje tekstury jako dane (`color 0` w liście assetów) i przelicza `SrgbToLinear` i `LinearToSrgb`.

### Ścieżka terenu

```hlsl
// wet_ground.material.hlsl (examples/world/ground_shader): grunt ciemniejszy i bardziej lśniący, gdzie mokry.
#define MATERIAL_PATHS MATERIAL_PATH_TERRAIN
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_PARAMETERS
struct MaterialParameters { float water_level; float wet_band; };
static const MaterialParameters kMaterialDefaults = {0.0, 0.6};
#include "poligon/material.hlsli"

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = TerrainSurface(input);   // grunt silnika
    float wet = 1.0 - saturate((input.absolute_position.y - material.water_level) / material.wet_band);
    surface.base_color *= lerp(1.0, 0.45, wet);
    surface.roughness = lerp(surface.roughness, 0.25, wet);
    return surface;
}
```

```cpp
terrain_config.material.shader_material.SetShader(wet_ground);   // TerrainMaterial::shader_material
terrain_config.material.shader_material.SetParameter("water_level", 0.0f);
```

- `TerrainMaterial::shader_material` to `Material` z shaderem (zbudowanym z `MATERIAL_PATH_TERRAIN`), jego parametrami, teksturami i danymi rysowania; z pozostałych pól działa tylko `color` (`SurfaceInput::color`). Bez shadera rysuje shader terenu silnika (`shaders/materials/terrain.material.hlsl`, paczka bez własnych funkcji: ścieżka terenu rysuje `TerrainSurface` dla materiału bez `Surface`).
- `TerrainSurface(input)` to grunt silnika (warstwy mieszane obrazami wag, mieszanie wysokością, kolor stromizn, kierunek gruntu z wysokości); `SampleTerrainLayers(input)` daje go w częściach (`TerrainLayers`: `base_color`, `normal`, `ground_normal`, `roughness`, `steep`, `far`). Wywołuje się je poza rozgałęzieniami, które różnią się między pikselami (biorą pochodne).
- Na ścieżce terenu `SurfaceInput::uv0` to miejsce piksela na mapie wysokości w punktach, `world_normal` wskazuje w górę (kierunek gruntu pochodzi z wysokości), `instance` jest pusty. `Vertex` dostaje punkt gruntu w `object_position` (przestrzeń obiektu terenu to świat względem kamery, fartuchy już opuszczone) i może go przesunąć przez `world_offset` w każdym przebiegu, także w cieniach i wektorach ruchu.
- Przebiegi: cienie, głębia (z wektorami ruchu) i scena; grunt jest pełny (`MATERIAL_BLEND` jest odrzucany) i jednostronny. W jego wariantach zdefiniowane jest `POLIGON_PATH_TERRAIN`; gdzie indziej funkcje terenu dają płaski biały grunt, więc jeden materiał może mieć też inne ścieżki (`TerrainSurface` na siatce jest po prostu biały).
- Pięć własnych tekstur materiału: tekstury terenu zajmują miejsca 5 do 7, 14 i 15 (Wiązania).

### Ścieżka wody

```hlsl
// muddy_water.material.hlsl (examples/world/ground_shader): mętna woda z pianą przy brzegu.
#define MATERIAL_PATHS MATERIAL_PATH_WATER
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_WATER
#define MATERIAL_HAS_PARAMETERS
struct MaterialParameters { float3 mud; float foam_depth; };
static const MaterialParameters kMaterialDefaults = {float3(0.09, 0.07, 0.03), 0.25};
#include "poligon/material.hlsli"

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = WaterSurface(input);   // fale
    surface.base_color = material.mud;               // światło rozpraszane z powrotem przez wodę
    return surface;
}

float3 Water(MaterialSurface surface, WaterInput water) {
    float3 color = DefaultWater(surface, water);
    float foam = saturate(1.0 - water.depth / material.foam_depth) * saturate(0.5 + 6.0 * (surface.normal.x + surface.normal.z));
    return lerp(color, WaterLightInWater(water) * 0.8, foam);
}
```

- `WaterMaterial::shader_material` tak samo (działa `color`); bez shadera rysuje shader wody silnika (`shaders/materials/water.material.hlsl`, bez własnych funkcji).
- Przebieg wody rysuje każdą powierzchnię na gotowej, jednopróbkowej scenie, testując i zapisując głębię: shader wierzchołków ścieżki mesh (`Vertex` może przesuwać powierzchnię: fale z prawdziwej geometrii), potem `Surface` (domyślnie `WaterSurface`: fale w `normal`, fale mniejsze od piksela w `normal_variance`, `color` z WaterMaterial w `base_color` i `roughness`), potem `float3 Water(MaterialSurface surface, WaterInput water)` (`MATERIAL_HAS_WATER`; domyślnie `DefaultWater`: załamanie i odbicie zmieszane prawem Fresnela, blik słońca, emisja), potem mgła odległości i zamglenie (chyba że `MATERIAL_OWN_FOG`) i przejście w grunt przy brzegu, razy `alpha` powierzchni. Na ścieżce wody `Light` i `Ambient` nie są wywoływane.
- `WaterInput` (`MakeWaterInput`): `position`, `to_camera`, `uv`, `ground` (to, co scena pokazuje prosto pod pikselem), `depth` (metry wody), `distance`, `sun_visibility`. Kroki są funkcjami do wywołania w częściach: `WaterWaveSlope`, `WaterLightInWater`, `WaterRefraction`, `WaterReflection`, `WaterFresnel`, `WaterSunHighlight`, oraz `WaterSceneColor(uv)`, `WaterSceneDepth(uv)` dla sceny pod wodą. W wariancie wody zdefiniowane jest `POLIGON_PATH_WATER`; gdzie indziej dają zwykłe wartości.
- Sześć własnych tekstur materiału: tekstury wody zajmują miejsca 6, 7, 14 i 15 (Wiązania).

### Dane rysowania i dodatkowy strumień wierzchołków

- **Dane rysowania**: `MaterialDrawData` (najwyżej 512 bajtów), wartości na rysowanie, nie na materiał: `Material::SetDrawData` na materiale przekazanym do rysowania. Przebieg głębi dostaje dane poprzedniej klatki dla rysowania z `object_id` (wektory ruchu); pozostałe używają bieżących w obu miejscach.
- **Dodatkowy strumień wierzchołków** (`MATERIAL_VERTEX_EXTRA`): `MeshVertexExtra`, 64 bajty na wierzchołek (`color`, `tangent` ze znakiem w w, `data0`, `data1`), drugi bufor wierzchołków przekazywany do `CreateMesh` i `CreateSkinnedMesh`. Modele dostają go z glTF `COLOR_0`, stycznych, `TEXCOORD_2` i `TEXCOORD_3`; cooker zachowuje go tylko dla siatek, których shader materiału go czyta. Siatka bez strumienia rysowana takim materiałem jest odrzucana z komunikatem.

### Wartości w czasie gry

```cpp
// Każdy materiał shadera, który sam nie ustawił "occlusion_direct", od następnego EndFrame.
renderer.SetMaterialShaderParameter(foliage, "occlusion_direct", look.occlusion_direct);

// Rodzaj rośliny daje swoim materiałom własne wartości (model użyty jako drzewo i jako krzak).
poligon::PlantSettings shrub;
shrub.shader_parameters = {{"normal_up", {0.5f}}, {"translucency", {1.4f}}};
```

- Materiał trzyma wartości domyślne shadera, dopóki sam nie ustawi parametru (`Material::SetParameter`, linia `parameter` w liście assetów, `PlantSettings::shader_parameters`); `MaterialShaderValues::parameters_set` ma bit na każde 4 bajty, które ustawił. Reszta idzie za bieżącymi wartościami shadera: `kMaterialDefaults`, dopóki `Renderer::SetMaterialShaderParameter(shader, name, value)` ich nie zmieni, w dowolnej chwili, dla każdego rysowania od następnego `EndFrame` (także terenu i wody). Plik wyglądu gry zmienia więc wszystkie liście naraz, a wartość podana dla rośliny albo assetu wygrywa z nim.
- `PlantSettings::shader_parameters` (nazwa i składowe; `int` i `uint` biorą liczby zaokrąglone) trafia do każdego materiału rodzaju, którego shader ma taką nazwę, i do jego poziomu impostora; `MakePlantKind` zatrzymuje program dla nazwy, której nie ma żaden shader materiałów, albo wartości, które nie pasują. `PlantSettings::normal_up` i `occlusion_direct` działają tylko na materiał standardowy.
- Ugotowany model pamięta tylko parametry nazwane w liście assetów, więc nowa wartość shadera nie wymaga ponownego gotowania.

### Impostory

- Materiał z `MATERIAL_PATH_IMPOSTOR` i `MATERIAL_HAS_CUSTOM` zachowuje swoje `MaterialCustom` na impostorach: wypiekanie zapisuje je do trzeciego obrazu (`Impostor::custom`, RGBA8; po ugotowaniu BC3), a impostor oddaje je `Light`, mieszane między klatkami jak kolory. `MaterialCustom` ma wtedy najwyżej dwa floaty (pola `float` albo `float2`), zapisywane jako 0 do 1; narzędzie je pakuje i rozpakowuje (`PoligonPackCustom`, `PoligonUnpackCustom`, generowane) i zatrzymuje budowanie dla czegokolwiek innego. Obraz jest czytany w miejscu 7 materiału, więc taki materiał ma siedem własnych tekstur.
- Takie impostory wypieka cooker z shaderami listy (`impostor bake`, [assets.md](assets.md)); `impostor_baker` wypieka zwykłe materiały pliku modelu, bez nich.
- Pozostałe dwie wartości trzeciego obrazu należą do silnika. Trzecia to udział piksela, który przy wypiekaniu dały części shadera materiału z `MaterialCustom`: impostor ma jeden materiał i jeden `Light`, a piksele innych materiałów rośliny (kora ze zwykłego materiału) oświetla światło silnika (`DefaultLight`, `DefaultAmbient`), mieszane według tego udziału; `Light` materiału działa tylko na jego własnych częściach. (Przy dwóch różnych shaderach z `MaterialCustom` w jednej roślinie oba liczą się jako własne, a shader materiału impostora czyta wartości drugiego: roślina powinna mieć jeden.) Czwarta to `translucent` taki, jaki dał `Surface`, więc impostor prześwituje tylko tam, gdzie jego siatka.
- Impostory dają `Light` rozrzut normalnych pod pikselem w `normal_variance`: wypieczone normalne wielu liści są mieszane (filtrowanie, mniejsze kopie, cztery klatki), zanim `Light` ruszy, a ich średnia jest tym krótsza, im bardziej się różnią (Toksvig: wariancja = (1 - długość) / długość; `ImpostorNormalLength(surface)` oddaje długość, 1 = wszystkie zgodne). Przekazywana normalna to średnia sprowadzona do długości 1. `Light` ostro nieliniowy w normalnej (prześwit liścia, który szybko rośnie tam, gdzie liść stoi między kamerą a słońcem) oświetla taką średnią dużo mocniej niż liście po kolei; `normal * ImpostorNormalLength(surface)` zbliża go do siatki. Zmierzone (`impostor_light_test`, 600 liści zwróconych na wszystkie strony, pod słońce, jako średnia po pikselach liści): siatka 0,64 do 0,70; impostor z normalną długości 1: 0,76 do 0,84 na 150 m i 0,81 do 0,94 na 600 m; ze skróconą normalną 0,66 do 0,74 na 150 m i 0,68 do 0,81 na 600 m (+3 do 6 % i +6 do 16 %, Vulkan wyżej, inaczej filtruje mniejsze kopie). Światło silnika tego nie czyta, więc obrazy zwykłego materiału się nie zmieniają.
- Impostor wypieczony bez trzeciego obrazu (starszy plik albo materiał standardowy) daje zera, udział własny 1 i prześwit, jak dotąd. Plik impostora (`poligon/render/impostor.h`, wersja 4) trzyma go jako `NAME_custom.png` (wersja 3, gdzie wszystkie cztery wartości były materiału, jest czytana z dwiema ostatnimi równymi 1); `.pmodel` w formacie 9 (wersja gotowania 10) za dwoma pozostałymi obrazami (trzeci obraz formatu 8 jest przy czytaniu pomijany: trzeba przegotować).
- Luka 34 (2026-11-04): `forest_scene` (medium i ultra, oba backendy, cztery widoki) jest identyczny co do bitu (jego impostory nie mają trzeciego obrazu, a światło silnika nie czyta rozrzutu); obrazy wszystkich testów też. Medium, mierzone na zmianę z buildem sprzed zmian: 8,4 do 8,6, 8,5 do 8,6, 6,3 do 6,4, 8,8 ms wobec 8,4 do 8,7, 8,5, 6,3, 8,8.
- Pamięć: trzeci obraz tej samej wielkości co pozostałe, tylko dla impostorów materiałów z własnymi wartościami (w ugotowanym modelu jeszcze jeden obraz BC3: +50 % dla takiego impostora).
- Obrazy wszystkich testów i `forest_scene` (medium i ultra, oba backendy) się nie zmieniły; medium, mierzone na zmianę z buildem sprzed zmian, 8,5 do 8,6, 8,5 do 8,6, 6,3 do 6,4, 8,8 ms wobec 8,6 do 8,7, 8,5 do 8,6, 6,3 do 6,4, 8,7 do 8,8.

### Warianty i potoki

| Ścieżka | Warianty wierzchołków | Warianty fragmentów (nieprzezroczyste) | Warianty fragmentów (mieszane) |
|---|---|---|---|
| mesh, skinned, instanced | po jednym na ścieżkę | `shadow`, `depth`, `scene` albo `scene_after_depth` | `blend` |
| impostor | karta silnika | `impostor` albo `impostor_after_depth` (`Light` materiału na wypieczonych obrazach) | brak |
| bake (z `impostor`) | ten z mesh | `bake` | brak |
| terrain | terenu (wysokości z obrazu wysokości, fartuchy) | `shadow_terrain`, `depth_terrain`, `scene_terrain` albo `scene_after_depth_terrain` | brak |
| water | ten z mesh | `water` (przebieg wody) | brak |

- Powstaje tylko to, czego renderer może użyć: `scene` z MSAA, `scene_after_depth` bez. Powstają oba tryby odrzucania ścian (`Material` jest jedno- albo dwustronny przy rysowaniu); cienie rysowane są bez odrzucania.
- **Potoki tworzy `Renderer::CreateMaterialShader`**, na wątku głównym, nigdy przy pierwszym rysowaniu; `GetMaterialShaderInfo` podaje ich liczbę i czas. Zmierzone: materiał testowy (4 ścieżki) 22 potoki w około 33 ms na Direct3D 12 i 2,6 ms na Vulkanie; liście z przykładu 13.

## Wiązania

SDL GPU daje etapowi 16 tekstur z samplerami, 8 tekstur storage, 8 buforów storage i 4 bufory uniform (`SDL_sysgpu.h`, wydanie 3.4, sprawdzone 2026-11-03).

Shader fragmentów oświetlonego wariantu:

| Miejsca | Co |
|---|---|
| tekstury 0 do 7 | materiału, w kolejności deklaracji; z `MATERIAL_READS_SCENE` miejsce 7 to scena za powierzchnią |
| tekstury 8 do 13 | klatki: kaskady cienia słońca, cienie reflektorów, mapa światła nieba, cień chmur, zasłonięcie nieba, zasłonięcie otoczenia |
| tekstury 14 i 15 | przebiegu: `blend` obraz mgły wolumetrycznej i głębia sceny; impostory ich obrazy |
| bufor storage (t16) | światła punktowe i reflektory z kafelkami |
| bufory uniform 0 do 3 | klatka, materiał (część silnika, potem `MaterialParameters`), rysowanie (część silnika, potem `MaterialDrawData`), światła |

- Zasłonięcie otoczenia miało przejść na teksturę storage, żeby zwolnić ósme miejsce dla `MATERIAL_READS_SCENE` (decyzja 4). SDL GPU odrzuca teksturę jednocześnie próbkowaną i czytaną jako storage (asercja w `SDL_CreateGPUTexture`), a inne shadery silnika ją próbkują, więc zostaje próbkowana i taki materiał ma 7 tekstur.
- Ścieżka terenu: tekstury terenu w miejscach 5 do 7 (wysokości, kolory warstw, mapy normalnych warstw) i 14, 15 (dwa obrazy wag), bufor storage jego warstw po buforze świateł (t17), jego wartości jako blok bufora uniform rysowania przed `MaterialDrawData`; jego shader wierzchołków ma wysokości w miejscu 5, a kafle za nimi. Ścieżka wody: tekstury wody w miejscach 6, 7 (jasność, do której dopasowała się ekspozycja, mapa lustrzana nieba) i 14, 15 (kopie koloru i głębi sceny), jej wartości tak samo w buforze uniform rysowania.
- Shader wierzchołków: tekstury 0 do 3 tekstury wierzchołków materiału, 4 mapa deptania; bufor storage macierze instancji albo stawów; bufory uniform klatka, obiekt, materiał, dane rysowania (bieżące i poprzednie).
- SDL kopiuje całą tabelę tekstur przy każdej zmianie materiału; tabele 16 miejsc kosztują 16 widoków tam, gdzie stare 11. Z naszymi łatkami SDL ([rendering.md](rendering.md), Backend) zmiana sterty jest poprawna, tylko wolniejsza; `descriptor_heap_test` i `many_materials_test` przechodzą z tym układem.

## Poziom 2: biblioteka HLSL

Instalowana z silnikiem (`include/poligon/shaders/poligon/*.hlsli`, na ścieżce dołączania obu funkcji CMake), wersjonowana z kontraktem. Funkcje przyjmują wartości; wiązania i układy buforów zostają prywatne (`engine/src/render/shaders/internal`).

| Nagłówek | Co |
|---|---|
| `poligon/material.hlsli` | kontrakt materiału: struktury, `POLIGON_MATERIAL_TEXTURE`, `DefaultSurface`, `ApplyNormalMap` |
| `poligon/pass.hlsli` | kontrakt przebiegu (Poziom 3) |
| `poligon/surface.hlsli` | `MaterialSurface`, `LightInput`, `ShadingContext`, `SunLight`, `LocalLightInput`, `DefaultLight`, `DefaultLightReflection`, `ThinLeafLight`, `DefaultAmbient`, `DefaultAmbientParts`, `HemisphereAmbient` |
| `poligon/frame.hlsli` | położenie i kierunek kamery, kierunek, kolor i kolor połysku słońca (`FrameSunSpecularColor`) |
| `poligon/brdf.hlsli` | odbicie GGX (`SurfaceReflection`, `SurfaceReflectionTwoColors` dla światła z osobnym kolorem połysku, `SurfaceReflectionTerms`), `EnvironmentBrdf` |
| `poligon/shadows.hlsli` | `SunVisibility`, `SpotShadow`, `CloudShadow` |
| `poligon/sky_light.hlsli`, `poligon/sky.hlsli` | `SkyIrradiance`, `SkyRadiance`, `SkyVisibility`, `HorizonSky`, `SkyColor` |
| `poligon/lights.hlsli` | światła punktowe i reflektory klatki |
| `poligon/fog.hlsli` | `ApplyDistanceFog`, `ApplyAerialPerspective` |
| `poligon/wind.hlsli` | `ApplyWind`, `WindNoise` |
| `poligon/terrain.hlsli` | `TerrainLayers`, `SampleTerrainLayers`, `TerrainSurface` (ścieżka terenu) |
| `poligon/water.hlsli` | `WaterInput`, `MakeWaterInput`, `WaterSurface`, `WaterWaveSlope`, `WaterLightInWater`, `WaterRefraction`, `WaterReflection`, `WaterFresnel`, `WaterSunHighlight`, `DefaultWater`, `WaterSceneColor`, `WaterSceneDepth` (ścieżka wody) |
| `poligon/normals.hlsli`, `poligon/depth.hlsli`, `poligon/color.hlsli`, `poligon/noise.hlsli`, `poligon/geometry.hlsli` | mapy normalnych, głębia na odległość i położenie, sRGB i luminancja, `InterleavedGradientNoise`, `KeptByFade`, ściany sześcianu |

Własne shadery silnika dołączają te same nagłówki (`shaders/common/*.hlsli` dołączają teraz bibliotekę), więc poprawka w niej trafia do każdego shadera.

## Poziom 3: własne przebiegi

```hlsl
// pulse.pass.hlsl (examples/render/custom_pass)
#define PASS_HAS_PARAMETERS
struct PassParameters { float3 center; float radius; };
static const PassParameters kPassDefaults = {float3(0.0, 0.0, 0.0), 10.0};
#include "poligon/pass.hlsli"
POLIGON_PASS_TEXTURE(Texture2D<float>, scene_depth)
struct PassOutput { float4 light : SV_Target0; };
PassOutput Pass(PassInput input) {
    float depth = scene_depth.Load(int3(int2(input.position.xy), 0));
    float3 place = WorldPositionFromDepth(input.uv, depth, PassInverseViewProjection());
    float ring = saturate(1.0 - abs(length(place.xz - pass_parameters.center.xz) - pass_parameters.radius));
    PassOutput output;
    output.light = float4(ring * float3(0.2, 2.0, 3.0), 1.0);
    return output;
}
```

```cpp
// poligon_add_render_pass_shader(my_game NAME pulse SOURCE shaders/pulse.pass.hlsl)
poligon::RenderPassDesc desc;
desc.point = poligon::RenderPassPoint::AfterWater;
desc.shader = &package;                                       // LoadShaderPackage("shaders/pulse.pshader", ...)
desc.outputs = {{"scene", poligon::RenderPassBlend::Add}};
const poligon::RenderPassHandle pulse = renderer.CreateRenderPass(desc, error);   // potok powstaje tutaj
// w każdej klatce, między BeginFrame a EndFrame:
poligon::RenderPassCall call(pulse);
call.SetParameter("radius", 12.0f);
renderer.DrawRenderPass(call);
```

- **Rodzaje** (`PASS_KIND`): `PASS_KIND_FULLSCREEN` (domyślny; `PassOutput Pass(PassInput input)` na piksel), `PASS_KIND_MESH` (`PassVaryings PassVertex(PassVertexInput input)`, potem `PassOutput Pass(PassVaryings input)`, dla `RenderPassCall::mesh` z `transforms` względem `origin`; `PASS_WRITES_DEPTH` zapisuje głębię sceny, tylko w `AfterOpaque`; `RenderPassDesc::double_sided`), `PASS_KIND_COMPUTE` (`void PassCompute(uint3 id)` w grupach `PASS_THREADS_X/Y/Z`, domyślnie 8 x 8 x 1; zapisuje cele przebiegu zadeklarowane `POLIGON_PASS_STORAGE_TEXTURE`; `RenderPassCall::groups`, a domyślnie tyle, by pokryć pierwszą teksturę storage).
- **Wyjścia**: `PassOutput` to własna struktura shadera z `SV_Target0` do `SV_Target3`; `RenderPassDesc::outputs` podaje dla każdego `"scene"` albo cel przebiegu oraz mieszanie (`Replace`, `Add`, `Alpha`). Wyjścia jednego przebiegu mają jeden rozmiar.
- **Cele** (`RenderPassDesc::targets`): własne obrazy przebiegu: `name`, `format` (`Rgba8`, `Rgba16Float`, `Rg16Float`, `R16Float`, `R32Float`), `scale` rozmiaru punktu, `history` (dwa obrazy zamieniane co klatkę; poprzednia klatka czytana jako `NAZWA_history`, zero w pierwszej klatce, po zmianie rozmiaru i po przeskoku kamery; `PassHasHistory()` mówi, który przypadek), `clear` (czyszczony co klatkę przed pierwszym zapisem). Tworzone na widok: okno i każdy render target mają własne, więc historie są na kamerę. `GetRenderPassTexture(pass, name, view)` daje cel jako teksturę dla materiałów i innych przebiegów.
- **Tekstury po nazwie**: `scene_color` (scena w punkcie; kopia, gdy przebieg też zapisuje scenę), `scene_depth` (odwrócona: 1 blisko, 0 niebo; w punktach po TAA nadal rozmiar rysowania), `motion` (wektory ruchu TAA; zero bez TAA), `ambient_occlusion` (biała, gdy wyłączone), a od `BeforeToneMapping` (przebieg we wcześniejszym punkcie, który je czyta, jest odrzucany) `bloom` (scena rozmyta w wielu rozmiarach, obraz poświaty silnika w połowie rozmiaru, zanim zostanie dodany; liczony zawsze, gdy czyta go przebieg, także przy wyłączonym `PostSettings::bloom` albo `bloom_strength` 0, kiedy nic z niego nie trafia do obrazu) i `exposure` (jeden piksel: mnożnik, który mapowanie tonów nakłada w tej klatce, `PostSettings::exposure` razy mnożnik automatycznej ekspozycji, zapisany raz na klatkę przed pierwszym przebiegiem, który go czyta); nazwa celu; `NAZWA_history`; wszystko inne ustawia wywołanie (`RenderPassCall::SetTexture`; rysowanie bez niej zatrzymuje program z komunikatem). Najwyżej 16 tekstur próbkowanych i 8 storage. Samplery: liniowy z obcinaniem; punktowy dla `scene_depth` i `motion`.
- **Klatka**, przez funkcje `pass.hlsli`: `PassViewProjection` (z jitterem przed TAA), `PassInverseViewProjection`, `PassUnjitteredViewProjection`, `PassPreviousViewProjection`, `PassProjectionInfo`, `PassCameraPosition`, `PassTime`, `PassSize`, `PassSceneSize`, `PassOutputSize`, `PassJitter`, `PassTemporalAa`, `PassFrameIndex`, `PassHasHistory`, `PassSunDirection`, `PassSunColor`. Położenia są względem kamery, jak rysuje renderer. `pass_parameters.NAZWA` czyta parametr (`PassParameters`, najwyżej 1024 bajty).
- `DrawRenderPass` dodaje uruchomienie do tej klatki; uruchomienia jednego punktu idą w kolejności wywołań. Potoki tworzy `CreateRenderPass`; obrazy powstają, gdy przebieg pierwszy raz działa w widoku.

| Punkt | Gdzie | Rozmiar |
|---|---|---|
| `AfterOpaque` | po scenie, pasach terenu i kalkomaniach, przed wodą | rysowania (`render_scale`), z jitterem |
| `AfterWater` | po wodzie, przed chmurami i mgłą | rysowania, z jitterem |
| `BeforeBlend` | po chmurach i mgle, przed materiałami mieszanymi | rysowania, z jitterem |
| `AfterBlend` | po materiałach mieszanych, przed TAA | rysowania, z jitterem |
| `BeforeToneMapping` | po TAA, cząsteczkach i bloomie | wyjścia z TAA, rysowania bez |
| `AfterToneMapping` | po mapowaniu tonów i gradacji, przed nakładką 2D | wyjścia |
| `AfterOverlay` | po nakładce 2D, przed oknami debugowania | wyjścia |

- Przed TAA przebieg rysuje kamerą z jitterem, więc TAA wygładza go razem ze sceną. Po mapowaniu tonów scena jest obrazem sRGB do wyświetlenia (shader czyta i pisze wartości liniowe; konwertuje karta).
- Przebieg, który testuje lub czyta głębię sceny, uruchamia przebieg głębi w klatkach, które inaczej by go pominęły.
- **Własna końcowa obróbka obrazu gry** (luka 39 portu): przebieg pełnoekranowy w `BeforeToneMapping`, zapisujący `"scene"` z `Replace`, czyta `scene_color` (liniowo, przed ekspozycją i krzywą tonalną), `bloom` i `exposure` i robi to, co ostatni shader starszej gry (rozmycie ku brzegom kadru, poświata albo lokalny kontrast wobec rozmytego obrazu, nasycenie zależne od jasności, barwa); potem silnik nakłada ekspozycję, krzywą tonalną, korekcję i tablicę kolorów. Przebieg w `AfterToneMapping` dostaje te same nazwy na obrazie do wyświetlenia. Rozważany był osobny rodzaj shadera końcowego i nie został wybrany (decyzja autora z 2026-11-14): robiłby to samo co taki przebieg. Przykład `examples/render/final_pass`, test `final_pass_test`. Koszt: nic, póki żaden przebieg ich nie czyta; `bloom` kosztuje łańcuch poświaty tam, gdzie poświata jest inaczej wyłączona (nic więcej, gdzie jest włączona), `exposure` jeden piksel.
- Nie dane przebiegom (na razie): obrazy cieni, cień chmur, zasłonięcie nieba, mapa światła nieba i obraz mgły. Przebieg, który ich potrzebuje, jest materiałem albo czeka na punkt, który je przekaże.

## Lista assetów i tekstury

```
shader leaves
source shaders/leaves.pshader            # zbudowana paczka, względem folderu źródeł

model trees/aspen
source veg/aspen.gltf
material Leaves                           # materiał modelu po nazwie, * dla wszystkich
material_shader leaves
parameter translucency_color 1.6 1.7 1.1
material_texture thickness from normal channels a format bc4 color 0
material_texture crown_occlusion file veg/aspen_crown.png
```

- Asset `shader` jest cookowany bez zmian (`NAZWA.pshader`); `AssetLibrary::LoadMaterialShader` ładuje go raz i tworzy jego potoki; modele, których materiały wskazują shader, ładują go przed wysłaniem na kartę.
- Blok `material`: `material_shader NAZWA`, `parameter NAZWA WARTOŚCI` (sprawdzane z paczką: nieznana nazwa, zła liczba albo wartość złego typu to błąd z numerem wiersza), `material_texture NAZWA from MIEJSCE` (`base_color`, `normal`, `orm`, `emissive`, `occlusion`: własny obraz materiału w pliku modelu) albo `file ŚCIEŻKA`, z `channels`, `format`, `color`. Tekstury shadera nazwane jak własne obrazy materiału dostają te obrazy bez wiersza.
- **Kanały** (assety tekstur i tekstury materiałów): `channels` wybiera dla wyniku kanał źródła na każdej pozycji (`r g b a`, `0`, `1`; jedna litera daje teksturę jednokanałową); `format` `bc1`, `bc3`, `bc4`, `bc5`, `rgba8` (domyślnie z kanałów: jeden BC4, dwa BC5); `color 0|1`. Tak alfa mapy normalnych, tracona w BC5, staje się `material_texture thickness from normal channels a`. Każdy wynik jest cookowany i dzielony jak każda inna tekstura.
- `.pmodel` w formacie 8 (wersja cookowania 9) dodaje trzeci obraz impostora; format 9 (wersja cookowania 10) oddaje jego dwie ostatnie wartości silnikowi. W formacie 7 (wersja cookowania 8): materiały pamiętają nazwę shadera, parametry i tekstury; siatki swój dodatkowy strumień, gdy jest czytany.
- BC7 wymagałoby nowej biblioteki (stb_dxt nie ma BC7); nie planowane.

## Budowanie

- Shadery kompilują się **tylko przy budowaniu gry**: DXC do DXIL i SPIR-V. Bez kompilatora w czasie działania; nic z DXC nie jedzie z grą.
- `poligon_shader_tool` (`tools/shader_tool`), budowany z silnikiem:
  1. kompilacja **refleksyjna** shadera do SPIR-V z zachowaniem wszystkich wiązań: pola parametrów i danych rysowania z typami i przesunięciami, tekstury w kolejności deklaracji (wiązania `__COUNTER__` w zestawach używanych przez tryb refleksji makr);
  2. **sonda**: shader obliczeniowy zapisujący przełączniki i wartości domyślne do bufora; DXC zwija je do stałych odczytywanych z SPIR-V. DXC bez słowa gubi inicjalizatory pól bufora stałych, stąd sonda;
  3. każdy wariant (materiał) albo etap (przebieg), do DXIL i SPIR-V, z pliku wejściowego pisanego przez narzędzie (numery miejsc, `#include` pliku gry, main silnika z `engine/src/render/shaders/internal`);
  4. sprawdzenie każdego wiązania z tym, co silnik poda SDL (materiał sięgający zasobu, którego przebieg nie ma, np. światła w przebiegu cieni, to błąd z nazwą wariantu), potem `.pshader` i plik zależności, więc zmiana dowolnego dołączonego pliku przebudowuje paczkę.
- `poligon_add_material_shader(CEL NAME n SOURCE f [OUTPUT_DIRECTORY d])` i `poligon_add_render_pass_shader(...)` (`cmake/PoligonShaders.cmake`) budują `d/n.pshader` (domyślnie `bin/shaders`) przed CELEM.
- **Błędy**: komunikaty DXC wskazują plik i wiersz gry. Błąd w plikach silnika (funkcja o złej sygnaturze) dostaje wiersz mówiący, że materiał nie pasuje do kontraktu, przed notatką DXC z wierszem gry. Sprawdzają to `shader_tool_reports_body`, `shader_tool_reports_signature` i `shader_tool_reports_pass`.
- Standardowy materiał silnika to paczka budowana tym samym narzędziem i wbudowana w bibliotekę.
- `--dxc FOLDER` mówi narzędziu, gdzie jest `dxcompiler.dll` z DXC (domyślnie folder narzędzia, do którego kopiuje go budowanie silnika). DXC od 1.8.2505 sam podpisuje DXIL (Microsoft otworzył skrót walidatora w 2024), więc `dxil.dll` Microsoftu nie jest używany; narzędzie ładuje go tylko, gdy leży obok starszego `dxcompiler.dll`, i odrzuca DXIL, który wyszedł niepodpisany (Direct3D 12 odrzuciłby go poza trybem dewelopera).
- **poligon-dev** zawiera narzędzie z `dxcompiler.dll` z DXC obok (licencja LLVM, `licenses/directx-dxc.txt`; bez `dxil.dll`, decyzja 8 niżej), bibliotekę, prywatne pliki wejściowe (`shaders/internal`) i obie funkcje CMake. `POLIGON_DXC_DIR`, gdy ustawione, wskazuje folder z innym `dxcompiler.dll`.
- **Przeładowanie na żywo** przyjdzie później i nic go nie blokuje: przebudować paczkę, wczytać ją i odtworzyć potoki między klatkami.

## Wersja kontraktu

`POLIGON_SHADER_CONTRACT_VERSION_MAJOR` i `_MINOR` (1.2) są w `poligon/material.hlsli`, `poligon/pass.hlsli` i w każdej paczce. Paczka innej wersji głównej jest odrzucana przy wczytaniu, z obiema wersjami w komunikacie; wersja poboczna tylko dodaje. Stałe: nazwy i sygnatury funkcji, pola struktur, przełączniki, makra tekstur, limity, ścieżki rysowania i punkty przebiegów. Niestałe: numery miejsc, układy buforów, kolejność przebiegów klatki poza punktami. 1.1 (2026-11-03) dodała ścieżki terenu i wody, `MATERIAL_HAS_WATER` z `Water`, `MaterialSurface::normal_variance`, `poligon/terrain.hlsli` i `poligon/water.hlsli`; paczki 1.0 wczytują się bez zmian. 1.2 (2026-11-06, luka 38 portu) dodała `LightInput::specular_color`, `HemisphereAmbient`, `SurfaceReflectionTwoColors`, `SurfaceReflectionTerms` i `FrameSunSpecularColor`; paczki 1.1 wczytują się bez zmian, ale ich skompilowany `DefaultLight` daje połyskowi `color` słońca, więc gra przebudowuje swoje paczki, żeby dostać `specular_color`.

## Materiały wbudowane na tym samym mechanizmie

Materiał standardowy (PBR, wycinanie, mieszanie, `normal_up`, `occlusion_direct`, mapa zasłonięcia na `uv1`, emisja, cienkie liście) to `engine/src/render/shaders/materials/standard.material.hlsl`, paczka budowana narzędziem i wbudowana; rysowanie i wypiekanie impostorów idzie przez warianty materiału. Obrazy: 7 testów obrazowych różni się od poprzednich jednym pikselem o 1/255, a `forest_scene` najwyżej 0,06 % pikseli o najwyżej 3/255, z tej samej arytmetyki w innej kolejności (funkcje biblioteki zamiast kodu wklejonego w shader); każdy inny test jest identyczny co do bitu.

Teren (`terrain.material.hlsl`) i woda (`water.material.hlsl`) to paczki na tym samym kontrakcie bez własnych funkcji (ścieżka terenu rysuje `TerrainSurface`, ścieżka wody `WaterSurface` i `DefaultWater`); ich stare shadery usunięto. Obrazy: ze 158 obrazów testów 156 jest identycznych co do bitu, `example_terrain_generator` różni się w 2 pikselach o 1/255 (a jeden to celowo zepsuty plik); `forest_scene` (medium i ultra, oba backendy, cztery widoki) w 0,0004 do 0,005 % pikseli o najwyżej 2/255, grunt w słońcu: oświetlenie biblioteki w innej kolejności, jak wyżej. Medium w czterech widokach 8,3, 8,3 do 8,4, 6,1 do 6,2, 8,6 do 8,7 ms wobec 8,2 do 8,4, 8,3, 6,1 do 6,2, 8,6 wcześniej. Znalezione po drodze: do 2026-11-03 narzędzie pomijało własne definicje wariantów, więc `POLIGON_BAKING` nigdy nie było zdefiniowane w wariancie wypiekania (impostory wypiekane materiałem standardowym dostawały `normal_up` i tylne ściany z zachowaną normalną jak na scenie); teraz jest. Potem, decyzją autora z 2026-11-03, mgła odległości na wodzie bierze kolor nieba (`Environment::fog_sky_color`) jak na każdej innej powierzchni, gdzie wcześniej miała własny kolor mgły: ma to znaczenie tylko tam, gdzie działa mgła odległości bez mgły objętościowej (`forest_scene` w low: daleka woda zanika teraz w zamgleniu razem z dalekim brzegiem; medium, ultra i każdy obraz testów bez zmian).

## Czego nie zrobiono

- **Poprzednie dane rysowania** tylko dla rysowań z `object_id`.
- **Dwa renderery naraz** w jednym procesie nie są obsługiwane (zamknięcie jednego wyłącza wideo SDL; testy tworzą je po kolei).

## Limity

| Co | Limit | Dlaczego |
|---|---|---|
| tekstury materiału | 8, albo 7 z `MATERIAL_READS_SCENE` | 16 miejsc SDL minus miejsca klatki i przebiegu |
| tekstury materiału na ścieżce terenu | 5 | tekstury terenu zajmują trzy miejsca materiału |
| tekstury materiału na ścieżce wody | 6 | tekstury wody zajmują dwa miejsca materiału |
| tekstury materiału z `MATERIAL_HAS_CUSTOM` i ścieżką impostora | 7 | własny obraz impostora zajmuje miejsce 7 |
| `MaterialCustom` na ścieżce impostora | 2 floaty, 0 do 1 | jeden obraz RGBA8, którego pozostałe dwie wartości należą do silnika |
| tekstury wierzchołków materiału | 4 | piąte miejsce zajmuje mapa deptania |
| parametry | 256 bajtów | wiersz bufora uniform materiału na rysowanie zostaje mały |
| dane rysowania | 512 bajtów | 10 walców i płat to 192 |
| dodatkowy strumień wierzchołków | 64 bajty na wierzchołek | kolor, styczna, 8 floatów |
| tekstury przebiegu | 16 próbkowanych, 8 storage | limity SDL na etap |
| wyjścia przebiegu | 4 | |
| parametry przebiegu | 1024 bajty | |
| punkty przebiegów | 7 | tabela wyżej |

## Testy i przykłady

Na obu backendach, z warstwą debugowania: `final_pass_test` (przebieg w `BeforeToneMapping` pokazujący `scene_color`, `bloom` i `exposure` i obrabiający obraz: `bloom` liczony przy `bloom_strength` 0 i niedodany, obróbka w granicach 3/255 od tego samego wzoru liczonego na procesorze, `exposure` ręczna i automatyczna, przebieg czytający `bloom` przed tym punktem odrzucony), `sun_light_test` (materiał, którego `Ambient` to `HemisphereAmbient`, pod niebem z modelu atmosfery: dół kuli ma kolor dolnej półkuli, a nowy kolor ustawiony przez `SetMaterialShaderParameter` w następnej klatce; `specular_color` słońca w jego odblasku), `material_values_test` (własne wartości shadera trafiają do materiałów, które ich nie ustawiły, i tylko do nich, złe nazwy i typy odrzucane; parametry rodzaju rośliny, `int` zaokrąglony, wygrywają z wartościami shadera; własna wartość wypieczona do trzeciego obrazu, zachowana przez plik impostora, a impostor oświetlony przez `Light` jak siatka), `material_shader_test` (parametry i tekstury po nazwie, dane rysowania, emisja z `Surface`, `Light` zastępujący domyślny, `Vertex` na obrazie, w cieniach i wektorach ruchu, ścieżki mesh, instanced, skinned i impostor z impostorem wypieczonym przez shader, mieszanie, dodatkowy strumień, złe nazwy i typy), `material_paths_test` (poziomy `Vegetation`, impostor wypieczony przez shader, `GroundCover`), `material_assets_test` (lista assetów, alfa mapy normalnych jako BC4, dodatkowy strumień z `COLOR_0`, pomyłki z numerem wiersza), `render_pass_test` (przebieg w każdym z siedmiu punktów, czytanie sceny przy jej zapisie, cel z historią i jej wyzerowanie przy przeskoku kamery, przebieg obliczeniowy, którego cel pokazuje inny przebieg przez `GetRenderPassTexture`, przebieg siatek zapisujący głębię i zasłonięty przez scenę z przodu, przebieg w widoku render targetu, przebieg pod TAA, pomyłki w opisie), `material_terrain_water_test` (shader gruntu barwi teren parametrem, przyciemnia go własną teksturą położoną na mapie wysokości i podnosi go przez `Vertex` ponad skrzynkę, z MSAA i bez, oraz na ścieżce mesh; shader wody, którego `Water` wołające `DefaultWater` wygląda jak woda silnika, którego `Water` zastępuje światło i którego `alpha` odsłania dno), testy `shader_tool_reports_*` (`shader_tool_reports_terrain_textures`: sześć tekstur na ścieżce terenu) i przykłady `material_shader`, `custom_pass`, `ground_shader`, `sun_light` i `final_pass`. `tools\package_dev.ps1` buduje `example_game` z poligon-dev z jednym shaderem materiału i jednym przebiegiem w każdej konfiguracji.

## Decyzje

Przyjęte przez autora 2026-11-03; każda jest zaznaczona w tekście wyżej.

1. Tekstury deklarowane jednym makrem, `POLIGON_MATERIAL_TEXTURE(TYP, NAZWA)`, bo SPIR-V dla SDL wymaga pary tekstura i sampler pod jednym wiązaniem, a DXC nie sparuje ich bez atrybutów.
2. Wartości domyślne parametrów w `static const MaterialParameters kMaterialDefaults`, odczytywane kompilacją sondy.
3. Własne narzędzie budowania na refleksji DXC; SDL_shadercross nie jest używany (jego refleksja daje tylko liczby, bez nazw i przesunięć; dodałby bibliotekę i dał mniej niż już daje DXC).
4. 8 tekstur materiału; zasłonięcie otoczenia jako tekstura storage. (W SDL GPU niemożliwe, zob. Wiązania: 7 tekstur dla `MATERIAL_READS_SCENE`.)
5. Teren i woda na tym samym mechanizmie (ścieżki `terrain` i `water`). (Zrobione 2026-11-03: Ścieżka terenu, Ścieżka wody.)
6. `Light` materiału na impostorach, z najwyżej czterema własnymi wartościami w trzecim obrazie. (Zrobione 2026-11-04: Impostory; 2026-11-04, luka 34 portu, dwie z nich przeszły na silnik.)
7. Dodatkowy strumień wierzchołków o stałym układzie (64 bajty) zamiast atrybutów definiowanych dowolnie przez materiał.
8. DXC z `dxil.dll` w `poligon-dev`, po przeczytaniu licencji. Przeczytana 2026-11-03 (`LICENSE-MS.txt` wydania DXC, którego używa vcpkg): binaria wydania są na licencji Microsoft DirectX Shader Compiler, która pozwala rozpowszechniać tylko kod wymieniony na „liście plików do dystrybucji w oprogramowaniu” (wydanie takiej listy nie ma) i tylko w aplikacji, która dodaje istotną funkcję, wiążąc każdego odbiorcę warunkami chroniącymi Microsoft i zwalniając Microsoft z odpowiedzialności. Nie ma jej na liście licencji z reguły 2 i nie jest jasno dozwolona. Ta licencja dotyczy tylko `dxil.dll`, biblioteki podpisującej: `dxcompiler.dll` jest na licencji LLVM (NCSA). Od DXC 1.8.2505 kompilator podpisuje otwartym skrótem walidatora i nie szuka `dxil.dll` (informacje o wydaniach DXC; Godot 4.3 pozbył się `dxil.dll` tak samo); sprawdzone na DXC z vcpkg z 2026-05-27, którego wynik z `dxil.dll` i bez niego jest identyczny co do bajtu. Decyzja autora z 2026-11-03: **poligon-dev zawiera `dxcompiler.dll`, a nie `dxil.dll`**. Wydana gra nie ma żadnego z nich, bo jej shadery budują się razem z nią.

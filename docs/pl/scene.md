# Scena i Application

Warstwa nad modułami silnika, w której gra mówi, co jest (encja z modelem, ciałem, światłem, dźwiękiem, kamerą), zamiast wołać moduły w każdym ticku i każdej klatce; systemy sceny to rysują, symulują, animują i odtwarzają. `Application` i `RunApplication` uruchamiają na niej całą grę: okno, renderer, świat flecs, fizykę, dźwięk, assety, wejście z nagrywaniem i odtwarzaniem, standardowy wiersz poleceń, poziom, pętlę i wyniki na końcu.

Nagłówki: `poligon/scene/scene.h`, `poligon/scene/scene_level.h`, `poligon/scene/application.h`. Biblioteka: `poligon_scene` (obszar `scene`, ponad każdym innym obszarem strony gry). Przykład: `examples/scene/scene`. Testy: `tests/scene/scene_test.cpp` (bez okna), `tests/scene/scene_model_test.cpp` (ugotowany model, klip, kość, dźwięk; oba backendy).

**Stan: zrobione**; stoją na tym edytor ([editor.md](editor.md)) i projekty gier ([project.md](project.md)).

## Nakładka, nie zamiennik

- Wszystko pod nią zostaje jak było i dalej można tego używać wprost, obok sceny albo bez niej. `poligon_runtime` nie zawiera sceny: gra, która jej chce, linkuje `poligon_scene` (`poligon_engine`, dla narzędzi, testów i przykładów, ją ma). Gra, która jej nie chce, buduje się i działa bez niej.
- Zasada obszaru: tylko używa modułów pod sobą i niczego w nich nie zmienia.

## Encje i komponenty

Encje to encje flecs ([ecs.md](ecs.md)), więc stan sceny jest w zrzucie stanu i w hashu. Komponenty to zwykłe wartości z zarejestrowanymi składowymi:

| Komponent | Co robi z nim scena |
|---|---|
| `Transform` (`poligon/core/math.h`) | gdzie jest encja względem rodzica (flecs `child_of`) albo w świecie |
| `WorldTransform` | liczony przez scenę przed (PreUpdate) i po (PostUpdate) systemach gry; tylko do odczytu, nie zapisywany |
| `ModelRenderer` | rysuje ugotowany model po nazwie (`AssetRef`), w pozie z `Animator` |
| `ShapeRenderer` | rysuje zwykły sześcian albo płaszczyznę w jednym kolorze: do prób, testów, edytora |
| `Animator` | stan `AnimationPlayer` jako wartość; `Scene::PlayAnimation(entity, "walk")` |
| `AttachToJoint` | stawia dziecko w kości modelu rodzica (karabin w dłoni, kamera przy oczach; kości bez wierzchołków zostawia `keep_joint`, [animation.md](animation.md)) |
| `RigidBody`, `Collider` | ciało statyczne albo dynamiczne w świecie fizyki (prostopadłościan, kula, kapsuła, walec albo trójkąty modelu); ciało dynamiczne przesuwa swoją encję |
| `CharacterController` | chodząca postać: gra ustawia `walk_velocity` i `jump`, scena ją przesuwa |
| `Light` | światło punktowe albo reflektor (reflektor wzdłuż -Z encji) |
| `SoundSource` | dźwięk z assetów przy encji, idący za nią; startuje sam albo przez `Scene::PlaySound`; jego `group`, `pitch` i `volume` (śledzone w trakcie grania) i `streamed` (czytany z pliku w trakcie grania: muzyka) |
| `Path`, `PathFollower` | droga przez świat (dzieci encji to jej punkty; zamknięta, gładka) i to, co się po niej porusza |
| `NavAgent` | idzie do miejsca, omijając przeszkody, po siatce nawigacji poziomu: jako `CharacterController` albo sam |
| `Trigger` | prostopadłościan albo kula, która zauważa wchodzące i wychodzące postacie i bryły dynamiczne: `inside`, `entered`, `left` oraz `Scene::SetTriggerHandler` |
| `ParticleSource` | cząstki w prostopadłościanie wokół encji (tylko rysowane, nie w skrócie) |
| `MaterialOverride` | materiały na tym, co rysuje encja (niżej) |
| `CameraComponent` | pierwsza aktywna to kamera sceny (`Scene::GetCamera`); słuchacz idzie za nią |

- Asset jest trzymany jako `AssetRef`, 64-bitowy hash nazwy (`Scene::GetAssetRef`), żeby komponent został wartością; nazwy trzyma scena.
- Inną encję trzyma `EntityRef` (cel wieżyczki, drzwi otwierane przyciskiem): numer żywej encji, więc zmiana nazwy, przeniesienie ani cofnięcie niczego nie psuje; `ref.Get(world)` daje encję albo 0, gdy jej już nie ma. Poziomy i prefaby zapisują, gdzie jest: od encji, która wskazuje (`./lid`, `../door`, `..`, `.`), gdy obie są pod tą samą encją najwyższego poziomu, żeby kopie i prefaby wskazywały na swoje; inaczej od góry (`gate/button`); `-` to żadna. Poziom, który wskazuje na nieistniejącą, otwiera się, zachowuje tekst i mówi o tym na strumieniu błędów oraz w kontroli poziomu (`Scene::FindLostEntityRefs`, `ResolveEntityRefs`). Plik prefaba trzyma tylko to, co wskazuje do jego wnętrza; co wskazuje na zewnątrz, zostaje zmianą tej jednej encji i nie da się tego zastosować do prefaba. Encja bez nazwy to tam `#N`, jej miejsce wśród rodzeństwa. Przykład: `example_references`; test: `entity_ref_test`.
- To, co nie może być wartością (ciało, postać, odtwarzacz animacji, głos), scena trzyma obok świata według encji; `PhysicsLink` pokazuje w zrzucie identyfikatory ciała i postaci. `Scene::Refresh(entity)` robi je od nowa, gdy narzędzie zmieniło encję ręcznie.
- Systemy: w `PreUpdate` położenia w świecie, potem robienie tego, czego brakuje (ciała, postacie, odtwarzacze; modele wczytywane po nazwie; dźwięki, które startują same). Systemy gry działają w `OnUpdate`. W `PostUpdate`: wejście postaci, krok fizyki (`SceneServices::step_physics`), ciała dynamiczne i postacie z powrotem do `Transform`, odtwarzacze animacji, znów położenia w świecie, położenia dźwięków, słuchacz i `AudioSystem::Update`.
- Ciała i postacie tylko dla encji bez rodzica w scenie. Ciała dynamiczne przesuwa się przez scenę (`SetBodyPosition`, `SetBodyVelocity`, `AddImpulse`, `SetCharacterPosition`), nie przez pisanie komponentów.
- `Scene::RequireComponent("Player", "CharacterController")`: pierwszy nic nie robi bez drugiego na tej samej encji. Edytor dodaje go razem z pierwszym i wcześniej nie pozwala zabrać; kontrola poziomu i start gry wypisują, czego brakuje. Nic nie jest dodawane w czasie gry ani przy czytaniu poziomu.
- Własny komponent gry trafia do poziomów, prefabów i edytora przez `Scene::RegisterComponent<T>()` po zarejestrowaniu jego składowych. `Scene::Describe("Deer.speed", tekst, minimum, maksimum)` mówi, czym jest komponent albo składowa: to podpowiedź w edytorze i to, co jego `describe` mówi agentowi; własne opisy sceny są w `scene_describe.cpp`. `GetDefaultLines` daje składowe komponentu takie, jakie są w nowym.

## Poziomy i prefaby (tekst)

Encje to bloki w pliku poziomu ([assets.md](assets.md), „Plik poziomu”); `LoadSceneLevel` daje własne wiersze poziomu do `ParseLevel`, a bloki scenie, `SaveSceneLevel` zapisuje jedno i drugie:

```
entity hunter
    prefab characters/hunter
    Transform.position 12 0.5 -40
    entity rifle
        AttachToJoint.joint AttachHandRight
        ModelRenderer.model weapons/rifle_243
    end
end
```

- Jeden wiersz na składową, która różni się od domyślnej wartości komponentu albo, dla encji z prefabu, od wartości prefabu; sam komponent w wierszu jest z wartościami domyślnymi; dzieci to bloki w bloku rodzica.
- Wartości jak w pliku ustawień obrazu: liczby tak krótko, jak czytają się dokładnie z powrotem, kwaterniony x y z w, wartości logiczne 0 albo 1, wyliczenia po nazwie, assety, klipy i kości po nazwie. Nieznany komponent albo składowa, zła wartość albo blok bez `end` to błąd, który podaje wiersz.
- Prefab to `NAZWA.prefab`: `poligon-prefab 1` i jeden blok. `Scene::Spawn(prefab, transform, error)` robi go w czasie gry. Skąd brać prefaby: `Scene::SetPrefabSource` (`MakePrefabFolderSource(folder)` czyta folder).
- **Co encja zmienia w swoim prefabie**: `child NAZWA ... end` zmienia dziecko zrobione przez prefab (zagnieżdżone, także dzieci prefabu w nim; `#N` to N-te dziecko bez nazwy), `without_child NAZWA` i `without_component NAZWA` zabierają, bloki `entity` dodają dzieci. To, co dotyczy dziecka, którego prefab już nie ma, jest pomijane z komunikatem.
- **Warianty**: prefab, którego własna encja ma `prefab BAZA`, to BAZA z jego zmianami. **Zagnieżdżanie**: dzieci prefabu mogą być z prefabów. Prefab, który zawiera sam siebie, to błąd.
- W kodzie (`example_prefabs`): `GetPrefabChanges`, `IsChangedFromPrefab`, `GetPrefabValue`, `GetPrefabRoot`; `RevertToPrefab` i `MakeAppliedPrefab` biorą jedną zmianę albo wszystkie, `MakePrefabText` zapisuje encję jako prefab albo wariant, `TurnIntoPrefab` i `UnpackPrefab` robią to, co mówią, `ForgetPrefabs` każe przeczytać zmienione pliki od nowa. To, gdzie stoi i jak jest obrócona encja na wierzchu, należy do poziomu i nie jest zmianą; jej skala jest.
- Nazwy encji są opcjonalne; flecs trzyma je unikalne wśród rodzeństwa, więc zajęta nazwa dostaje `_2`, `_3`.
- Zapis gry: `SaveEntities(entities, components)` pisze wybrane encje jako bloki, `ApplyEntities` nakłada je w miejscu, `CreateParts` od razu robi ciała i postacie ([save_games.md](save_games.md)).

## Materiały (tekst)

Materiał to `NAZWA.material`, powierzchnia po nazwie (`poligon/assets/material_asset.h`; `example_materials`):

```
poligon-material 1
shader leaves
color 0.8 0.7 0.5 1
roughness 0.4
texture base_color bark/oak
parameter sway 0.03
```

- Ma tylko to, co ustawia; reszta jest z materiału, na który jest położony. Wartości to te ze `struct Material`; `texture` podaje teksturę z listy assetów (`-` to brak), w materiale standardowym `base_color`, `normal`, `orm`, `emissive` albo `occlusion`, z shaderem jedną z jego własnych; `shader` to ugotowany shader materiału ([shaders.md](shaders.md)), a `parameter` jego parametr. `ParseMaterial` podaje wiersz błędu.
- Komponent `MaterialOverride` kładzie do czterech materiałów na to, co rysuje encja, po kolei: na część modelu (materiał modelu po nazwie, spacje jako `_`, albo `#N`), na cały albo na ShapeRenderer. Własne tekstury modelu zostają tam, gdzie materiał żadnej nie podaje, także pod shaderem z teksturami o tych samych nazwach.
- `Scene::SetMaterialSource` (`MakeMaterialFolderSource(folder)`; `ApplicationConfig::material_folder`, `materials` projektu) mówi, skąd je brać; `LoadMaterials` wczytuje używane, z shaderami i teksturami (robią to odczyt poziomu i `Application`); `ForgetMaterials` czyta zmienione pliki od nowa. To, co jest nie tak z materiałem, jest mówione raz i pamiętane (`GetMaterialErrors`): reszta jest nakładana.

## Application

```cpp
class Hunt : public poligon::Application {
    void OnSetUpInput(poligon::Input& input) override;   // akcje i przypisania
    void OnCreateWorld() override;                       // komponenty i systemy gry
    void OnStart() override;                             // po wczytaniu poziomu
    void OnTick(const poligon::TickInfo& tick) override; // przed systemami
    void OnCamera(poligon::Camera& camera) override;     // zmiana kamery sceny
    void OnDraw() override;                              // więcej rysowania, między BeginFrame a EndFrame
    void OnDebugWindows() override;                      // okna ImGui (nigdy bez okna)
};
int main(int argc, char** argv) {
    poligon::ApplicationConfig config;
    config.name = "hunt";
    config.asset_paths = {"data/cooked"};
    config.level = "data/levels/reserve.level";
    config.prefab_folder = "data/prefabs";
    Hunt hunt;
    return poligon::RunApplication(hunt, config, argc, argv);
}
```

- `ApplicationConfig::ui_folder` (folder `ui` projektu): gdy istnieje, gra ma interfejs (`GetUi`, `GetUiActions`; [ui.md](ui.md)), jego akcje są dodawane przed `OnSetUpInput`, co tick bierze wejście przed `OnTick`, jest rysowany po `OnDraw`, a Escape jest jego „wstecz” zamiast kończyć grę.
- `ApplicationConfig::project` podaje plik projektu gry ([project.md](project.md)), który uzupełnia puste assety, poziom, prefaby i ląd.
- Wiersz poleceń: standardowe opcje ([game_loop.md](game_loop.md)) plus `--project PATH`, `--level PATH`, `--assets PATH;PATH`, `--land PATH` i własne z konfiguracji (`ApplicationConfig::options`, czytane z `GetOptions().extra`). Ścieżki z konfiguracji są względem folderu programu, te z wiersza poleceń względem bieżącego folderu.
- Na końcu wypisuje `ticks=`, `frames=` (bez okna) i `state_hash=` oraz zapisuje `--dump-state`, `--dump-frame`, `--record` i `--hash-log`, jak gra toy.
- Wygląd: `ApplicationConfig::render_settings`, plik `render_settings` poziomu, `--render-settings`, potem `--quality`. Klawisze w oknie: Escape kończy, Tab chowa okna (ustawienia obrazu, statystyki klatki, świat, okna gry), F wolna kamera.
- Rzeczy postawione ręcznie w poziomie (wiersze `object`) są rysowane i dostają statyczne ciało ze swoich trójkątów, na lądzie (na najniższym miejscu pod środkiem i rogami podstawy, żeby żaden róg nie wisiał w powietrzu) albo na wysokości 0 bez niego.
- Poziom, który podaje świat, ma swój ląd ([assets.md](assets.md), Ląd poziomu): `GetLand`. Jest wypiekany do `ApplicationConfig::land_folder` (`--land PATH`), gdy jest nieaktualny, rysowany wokół kamery, z ciałami wokół każdego ruchomego ciała i postaci sceny przed każdym tickiem (tylko według stanu gry). Bez encji kamery widok zaczyna się w miejscu startu poziomu. `Environment::wind_time` to czas gry.
- Wszystko jest pod ręką: `GetRenderer`, `GetPhysics`, `GetAudio`, `GetAssets`, `GetInput`, `GetWorld`, `GetScene`, `GetLevel`.

## Nawigacja

`NavMesh` (`poligon/world/navigation.h`, na Recast i Detour): dokąd może dojść postać i droga z miejsca do miejsca. `BuildNavMesh` robi ją z trójkątów, kafel po kaflu (48 m przy domyślnej komórce 0,25 m, najwyżej 8192 kafle); te same trójkąty dają te same bajty, a ta sama siatka te same drogi, więc agenci są powtarzalni. `nav.build` w edytorze robi `POZIOM.navmesh`, który poziom podaje (`navmesh PLIK`), a `Application` daje scenie (`Scene::SetNavMesh`). Test: `scene_parts_test`.

## Gra wewnątrz innego programu

`GameSession` (`poligon/scene/game_session.h`) uruchamia `Application` tick po ticku z rendererem i assetami gospodarza: to robi Play w edytorze. `Start` bierze grę, jej konfigurację i poziom jako tekst; `Tick` to jeden tick, `Draw` obraz z kamery gry albo innej, `GetInput().HoldAction` daje wejście, `GetLevelText` to wszystko jako poziom, z którego można iść dalej. Ma własny świat flecs, fizykę i dźwięk. Po tych samych tickach z tego samego poziomu skrót stanu jest taki jak w programie gry (`editor_build_test`: 120 ticków, gra z szablonu z postacią, fizyką i skryptami).

## Zmierzone i sprawdzone

- `scene_test`: skrzynia z prefabu spada 3 m na statyczny prostopadłościan gruntu i leży na 0,48 m (promień wypukłości Jolta); postać idzie 1 m/s przez 2 s (z 5 m na 6,98 m) po ziemi; światło pod postacią idzie za nią z dokładnością 1e-9 m; zapisany poziom ma skrzynię jako jej prefab plus jeden wiersz, sam `Collider`, tylko zmieniony zasięg światła; odczytany i zapisany znów daje ten sam tekst; dwie sceny z niego są identyczne po 90 tickach; liczba double po odczycie jest ta sama co do bitu; błędy podają wiersz (nieznany komponent, wartość wyliczenia, blok bez end, brak prefabu); usunięcie encji usuwa jej ciało.
- `material_override_test` (oba backendy): materiały czytane, zapisywane i odrzucane z wierszem; na kuli kolor, świecenie i jeden na drugim; własny shader gry z wartością domyślną i ustawioną; shader wymieniony w trakcie użycia (`AssetLibrary::ReloadMaterialShader`); brakujący shader, materiał i parametr zgłoszone.
- `prefab_test`: poziom, który zmienia, zabiera i dodaje dzieci prefabu, prefabu w nim i dzieci bez nazw, zapisuje się tak samo i daje ten sam świat; warianty; encja zapisana jako prefab i jako wariant z prefabem w środku; zmiany cofane i wpisywane do prefabu po jednej i wszystkie naraz; rozpakowanie; prefab, którego nie da się odczytać. `prefab_commands_test`: to samo przez edytor.
- `scene_model_test` (oba backendy): klip ugotowanego ramienia nazwany w poziomie gra; atrapa karabinu na `grip` jest w połowie w (9,753; 1,460; 0), tam gdzie klip stawia kość (z dokładnością 2e-3 m), i zachowuje swoją skalę; klip, kość i model zapisują się z powrotem po nazwie; zapętlony dźwięk 5 m przed kamerą słychać po obu stronach tak samo; narysowane raz.
- `example_scene`: poziom z `examples/scene/scene` z wieżą z dwóch skrzyń, trzecią zrzuconą w ticku 30 (leży na 2,49 m), znakiem obracanym przez własny komponent gry `Spinner`, lampą i kamerą.
- `example_scene_land`: ląd 512 m z jeziorem wypieczony przy pierwszym uruchomieniu; skrzynia spuszczona z poziomu leży 0,51 m nad gruntem pod nią, postać zrobiona w miejscu startu stoi na gruncie (0,02 m); dwa uruchomienia dają ten sam skrót stanu.

## Uproszczenia (nazwane)

- `Animator` gra tylko warstwę 0 i pomija root motion; gra, która potrzebuje warstw albo root motion, trzyma dla tej encji własny `AnimationPlayer`.
- `RigidBody` jest statyczne albo dynamiczne; ciał kinematycznych (przesuwanych przez grę, pchających inne) jeszcze nie ma.
- Trigger patrzy na środki, nie na kształty. Agent pyta o drogę co tick (nie trzyma stanu), a agenci nie ustępują sobie nawzajem. Siatka nawigacji ma to, co stoi: bryły statyczne (kule, kapsuły i walce jako prostopadłościany), rzeczy postawione ręcznie, ląd tam, gdzie woda nie jest głębsza niż 0,7 m; bez roślin.
- Materiał kładzie się na modele i kształty encji, nie na rośliny, teren, wodę ani rzeczy postawione ręcznie. Na modelu, którego własny materiał ma shader, materiał bez shadera ten shader zostawia.
- Dziecko prefabu zachowuje w poziomie nazwę i rodzica (po nazwie zapisują się jego zmiany). Zmieniona wartość prefabu zagnieżdżonego trafia przy Apply do prefabu, który go zawiera, nie do zagnieżdżonego. Unpack rozkłada wszystko, także prefaby w środku.
- To, co daje prefab, jest pamiętane raz na prefab (1000 sztuk po dwie encje: 265 ms z tym i bez tego, 806 ms, gdy każda pamiętała swoje).
- Prefaby są czytane z folderu, nie z ugotowanych assetów ani z archiwum.
- `Scene::LoadModels` wczytuje wątkami ładowania, ale na nie czeka (bez paska ładowania).

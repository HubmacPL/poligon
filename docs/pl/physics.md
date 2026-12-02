# Fizyka

Bryły, które spadają, zderzają się i zatrzymują, postać, która po nich chodzi, i promienie do pytania, co leży w danym kierunku.

Nagłówek: `poligon/physics/physics.h`. Przykłady: `examples/physics/physics`, `examples/physics/convex_shapes`. Testy: `tests/physics/physics_test.cpp`, `tests/physics/convex_shapes_test.cpp`.

## Jak to działa

- Pracę wykonuje biblioteka Jolt Physics (MIT). Nic z niej nie wystaje poza `physics.cpp`; cały interfejs to `PhysicsWorld`.
- Jednostki: metry, kilogramy, sekundy. +Y to góra. Grawitacja to `PhysicsConfig::gravity`.
- Pozycje są `double` (`glm::dvec3`): pozycje brył i postaci, początki i trafienia promieni, początki pól wysokości, granice. Jolt jest budowany z `JPH_DOUBLE_PRECISION` z naszego portu nakładkowego `ports/joltphysics` (port vcpkg tego samego Jolta 5.6.0 z `DOUBLE_PRECISION=ON`; kod Jolta bez zmian). Prędkości, rozmiary i obroty zostają `float`. `GetTransform` zwraca `poligon::Transform` (patrz „Pozycje w świecie i rysowanie względem kamery” w [rendering.md](rendering.md)).
- Daleko od początku układu działa tak samo jak blisko: `physics_test` stawia ląd, leżącą skrzynię i idącą postać 16 km dalej (22,6 km od początku układu) i wymaga, żeby skrzynia stała w miejscu z dokładnością 0,1 mm przez 600 ticków, a marsz kończył się tam, gdzie blisko początku, z dokładnością 1 mm (zmierzone: 0 m i 2e-12 m). Jolt trzyma pozycje w double, a zderzenia liczy we float względem pobliskiego punktu, więc precyzja nie spada z odległością.
- Renderer nic nie wie o fizyce. Gra pyta świat, gdzie jest bryła (`GetTransform`), i rysuje tam siatkę.
- `Step(delta_seconds)` przesuwa świat o jeden tick. Wołać raz na tick z długością ticku, nigdy ze zmierzonym czasem.

## Bryły

- Bryła **statyczna** nigdy się nie rusza (grunt, drzewa, ściany). Bryła **dynamiczna** (`BodySettings::dynamic = true`) ma masę (`mass`), spada i daje się popychać.
- Kształty: `AddBox(half_size)`, `AddSphere(radius)`, `AddCylinder(half_height, radius)` (pionowy), `AddCapsule(half_height, radius)`, `AddMesh(vertices, indices)` dla dowolnych trójkątów, tylko statycznie (grunt), oraz `AddConvexHull` i `AddCompound` (niżej). Rozmiary to połowy wymiarów; `BodySettings::position` to środek kształtu.
- `friction` (tarcie): 0 to lód, 1 to guma. `bounciness` (sprężystość): 0 nie odbija się, 1 odbija się tak szybko, jak przyleciało; z dwóch stykających się brył decyduje bardziej sprężysta.
- Każde `Add...` zwraca `BodyHandle`. Uchwyty mają numery 1, 2, 3... w kolejności dodawania brył, a numer nigdy nie jest używany ponownie. `GetLastBodyId()` i `IsBody(handle)` pozwalają narzędziu odwiedzić każdą bryłę.
- Odczyt: `GetPosition`, `GetRotation`, `GetVelocity`, `GetAngularVelocity`, `GetTransform`, `GetBounds`, `IsAsleep`, `IsDynamic`. Bryła, która się zatrzymała, zasypia i nic nie kosztuje, dopóki coś jej nie dotknie.
- Zmiana: `SetPosition` (od razu, przez wszystko), `SetVelocity`, `AddImpulse` (impuls = masa razy pożądana zmiana prędkości), `RemoveBody`.

## Bryły wypukłe i ciała złożone

**Bryła wypukła** (convex hull) to najmniejszy wypukły kształt wokół zbioru punktów (jak folia naciągnięta na nie). **Ciało złożone** (compound) to jedno ciało z kilku kształtów.

- `AddConvexHull(points, count, convex_radius, settings)` albo bez promienia dla domyślnego. Statyczne lub dynamiczne. Punkty są względem `settings.position`, jak w `AddMesh`, a `GetPosition` zostaje podaną pozycją, gdziekolwiek leży środek punktów. Punkty wewnątrz bryły można podać, są pomijane. Robi to `JPH::ConvexHullShape`.
- **Promień powłoki** (`kDefaultConvexRadius`, 5 cm, jak w Jolt): Jolt zaokrągla narożniki i krawędzie tym promieniem, do wnętrza punktów: ściany zostają tam, gdzie stawiają je punkty, kształt nie rośnie, a tylko narożniki i krawędzie tracą do około 5 cm. Zderzenia liczą się wtedy na kształcie pomniejszonym o promień z marginesem, co jest tańsze i stabilniejsze niż ostre narożniki. Jolt sam obniża promień na kształtach cienkich lub ostrych (do połowy najmniejszego wymiaru i tak, by żaden narożnik nie przesunął się o więcej niż 5 cm). 0 zostawia wszystkie narożniki ostre, a zderzenia kosztują więcej.
- `AddCompound(parts, count, settings)`: jedno ciało statyczne przez `JPH::StaticCompoundShape`; `settings.dynamic` równe true to błąd krytyczny, jak w `AddMesh`. `CompoundPart` to prosta struktura: `kind` (`ShapeKind::Box`, `Sphere`, `Capsule`, `Cylinder`, `ConvexHull`), `position` i `rotation` względem ciała oraz rozmiary danego rodzaju. Punkty części są czytane tylko w czasie wywołania.
- `MakeCapsulePart(a, b, radius)` i `MakeCylinderPart(a, b, radius)` biorą dwa punkty końcowe w dowolnym położeniu, a położenie, obrót i połowę wysokości liczą same. W kapsule `a` i `b` to środki okrągłych końców, w walcu środki płaskich denek.
- Promienie podają całe ciało w `RayHit::body`, nie część. Części nie da się usunąć osobno; `RemoveBody` zabiera całe ciało.
- Różne promienie na końcach: Jolt ma `TaperedCylinderShape` (statyczny i dynamiczny) i nie jest używany, bo jeszcze nic go nie potrzebuje.

### Złe dane

`AddConvexHull` i `AddCompound` nigdy nie kończą programu z powodu złych danych kształtu, bo gra wczytująca 1125 kształtów z cudzych plików nie sprawdzi ich wszystkich wcześniej. Wywołanie zwraca nieważny `BodyHandle` (`id` 0), nic nie dodaje, a `GetLastShapeError()` podaje `problem`, `part` (w ciele złożonym, od 0) i `message`; sukces to czyści. Nic nie jest zastępowane innym kształtem: co zrobić z odrzuconym kształtem, wybiera gra, we własnym kodzie i tam to widać. Ciało złożone z jedną złą częścią jest odrzucane w całości; gra może pominąć tę część i wywołać ponownie.

| Dane | Co robi sam Jolt | Co robimy my |
|---|---|---|
| null, mniej niż 3 punkty, brak części | błąd | `NoPoints` |
| NaN lub nieskończoność | nie sprawdza: śmieci albo zawieszenie | `NotFinite` (punkty, rozmiary, położenie, obrót) |
| wszystkie punkty w jednym miejscu lub na prostej | błąd | `Flat` |
| wszystkie punkty na płaszczyźnie albo 3 punkty | przyjmuje, objętość 0: bez wnętrza i bez masy | `Flat` |
| cieńsza niż 2 mm (`kMinConvexHullThickness`), wg odległości środka od najbliższej ściany | przyjmuje | `Flat` |
| bryła wymagająca ponad 256 narożników | zostawia 256, resztę porzuca bez błędu: bryła mniejsza niż żądana | `TooManyCorners` |
| ponad 256 punktów, najwyżej 256 narożników | dobrze, punkty wewnętrzne są pomijane | przyjęte (w teście 5008 punktów) |
| ujemny promień powłoki, rozmiary do 0 włącznie, pokrywające się końce kapsuły lub walca, obrót z samych zer | błąd albo asercja | `BadSize` |
| wszystko inne, co Jolt odrzuca (bryła, której nie domknie, ciało złożone za głębokie) | błąd | `Refused`, ze słowami Jolta |

`settings.dynamic` w ciele złożonym zostaje błędem krytycznym: to pomyłka w kodzie, nie w danych. Pełny świat (`max_bodies`) też zostaje krytyczny.

### Ile to kosztuje

Zmierzone 2026-11-02 w presecie `release`, na procesorze maszyny z GTX 980 (6 rdzeni). Punkty na kuli, więc każdy punkt jest narożnikiem, a to przypadek najdroższy:

| Punktów w bryle | 8 | 16 | 24 | 32 | 64 | 128 | 255 |
|---|---|---|---|---|---|---|---|
| Budowa i dodanie, µs | 17 | 41 | 68 | 103 | 251 | 654 | 1759 |

Łata brył z 24 punktów dodawanych po kolei: 100 w 6,7 ms, 300 w 20 ms, 1125 w 76 ms; ciała złożone z 5 części, w tym jedna bryła z 24 punktów: 7,3, 21, 82 ms. Usuwanie: 0,9 ms na 1125. Build Debug jest około 15 razy wolniejszy (bryła z 24 punktów około 800 µs).

Źródło Immediate robi to wszystko na wątku wywołującym tuż przed tickiem, także `Load`, więc łata 300 brył to widoczne szarpnięcie o jedną lub dwie klatki; przy przesunięciu okna w jednym ticku mogą przyjść trzy łaty. Silnik jeszcze tego nie łagodzi. Dwa wyjścia, żadne niezbudowane:

- **Jeden kształt dla wielu ciał** (cache po modelu): każdy odrębny kształt buduje się raz i współdzieli; ciało kosztuje wtedy około 0,7 µs (zmierzone na kuli). Kosztem jest mały typ uchwytu w interfejsie (`PhysicsShape`, `MakeConvexHull`, `AddBody(shape, settings)`). Pomaga dokładnie na tyle, na ile modele się powtarzają.
- **Budowa wstępna w wątku wczytującym**: `Load` źródła Immediate działa na wątku wywołującym, więc samo przeniesienie pracy do `Load` nic nie daje; kształty musiałoby zbudować wcześniej źródło Background, zanim będą potrzebne źródłu Immediate. Budowa kształtu nie dotyka żadnego świata, a `ConvexHullBuilder` nie ma wspólnego stanu i zależy tylko od punktów, więc wynik jest ten sam w każdym wątku (odczytane z kodu Jolta, nieprzetestowane, bo to nie jest zbudowane). Usuwa szarpnięcie także dla kształtów, które się nie powtarzają, a kosztuje ten sam typ uchwytu i drugie źródło.

### Determinizm

Bryły wypukłe i ciała złożone to zwykłe ciała: `convex_shapes_test` porównuje `HashState()` we wszystkich 300 tickach dwóch przebiegów. Którekolwiek źródło je wprowadza, to, na czym stoi symulacja gry, musi być źródłem Immediate (patrz [streaming.md](streaming.md)).
- `SaveState()` i `LoadState()` przechowują świat do zapisu gry: czytelne wartości każdego ciała i postaci oraz własny stan Jolt całości; w świecie zrobionym tak samo idzie dalej dokładnie ([save_games.md](save_games.md)).

## Postacie

- Postać to gracz albo cokolwiek innego, co chodzi: pionowa kapsuła, której nie popycha się jak bryłę, tylko mówi się jej, dokąd chce iść.
- `AddCharacter(settings)`: `position` to miejsce stóp; `height`, `radius`; `max_slope_degrees` (na bardziej strome zbocza nie da się wejść); `step_height` (na progi tej wysokości wchodzi się bez skoku); `jump_speed`.
- Co tick: `SetCharacterInput(character, walk_velocity, jump)`, potem `Step`. Świat trzyma postać na ziemi, poza ścianami, i każe jej spadać, gdy pod spodem nic nie ma.
- `GetCharacterPosition` (stopy), `GetCharacterVelocity`, `IsCharacterOnGround`, `SetCharacterPosition`.
- Postać stojąca na zboczu nie zsuwa się z niego. Bryły nie czują postaci: nie umie ona jeszcze popchnąć skrzyni.

## Promienie

- `CastRay(origin, direction, max_distance)` zwraca pierwszą bryłę na drodze promienia: `hit`, `distance`, `position`, `normal` (w którą stronę zwrócona jest powierzchnia) i `body`. Postacie i bryły na kościach nie są trafiane (bryły na kościach: z `RayFilter`, niżej).
- Zastosowania: w co trafia strzał, jak wysoko jest grunt pod punktem, czy coś stoi między dwoma punktami.

## Bryły na kościach: trafienie w zwierzę

Strzał musi wiedzieć, w którą część zwierzęcia trafił. Bryły na kościach postaci ze skórą idą za jej pozą, a promienie je trafiają:

```cpp
// Raz na postać: kapsuły (albo pudełka, kule) tam, gdzie leżą na modelu w pozie, w której
// modelowano jego siatkę (przestrzeń modelu), każda na kości, za którą idą jej wierzchołki.
const std::vector<poligon::BoneShape> shapes = {
    poligon::MakeBoneCapsule(skeleton.FindJoint("Spine"), {0, 0.9f, -0.6f}, {0, 0.9f, 0.6f}, 0.3f),
    poligon::MakeBoneCapsule(skeleton.FindJoint("FrontLeg"), {0, 0.8f, 0.5f}, {0, 0.1f, 0.5f}, 0.06f)};
const poligon::BoneShapesHandle deer = world.AddBoneShapes(shapes.data(), 2, skeleton_joint_count);
// W każdym tyknięciu, po przesunięciu animacji, z tym samym położeniem, które dostaje DrawModel:
world.SetBoneShapesPose(deer, origin, local, player.GetJointMatrices().data(), skeleton_joint_count);
// Strzał (bez własnych brył myśliwego):
poligon::RayFilter filter;
filter.ignore_bone_shapes = hunter;
const poligon::RayHit hit = world.CastRay(muzzle, direction, 800.0f, filter);
// hit.bone_shapes == deer, hit.joint: która kość; hit.position, hit.normal jak dla brył.
```

- Bryła porusza się tak jak wierzchołki jej kości: położeniem modelu (`origin`, `local`) razy macierz kości z `AnimationPlayer::GetJointMatrices`, więc opisuje się ją raz, w przestrzeni modelu, i nie trzeba macierzy bind. Z tych macierzy brany jest tylko obrót i przesunięcie (osie wyprostowane i długości 1), nie skala: rozmiary są takie, jak podane.
- Każda bryła to kinematyczne ciało Jolt we własnej warstwie, która z niczym się nie zderza, więc bryły na kościach nie pchają i nie są pchane, a postacie przez nie przechodzą. `SetBoneShapesPose` je stawia (`SetPositionAndRotation` z Jolt, bez budzenia); są w `HashState`.
- `CastRay` bez filtra nie trafia brył na kościach, jak dotąd; `CastRay(..., RayFilter)` trafia też je, chyba że `hit_bone_shapes` jest fałszem, i pomija bryły jednej postaci (`ignore_bone_shapes`) i jedno ciało (`ignore_body`). Trafienie w bryłę na kości daje `bone_shapes`, `bone_shape` (indeks w tablicy podanej do `AddBoneShapes`) i `joint`; `body` jest wtedy nieważne.
- `FindNearestSkinVertex(model, joint_matrices, joint, point)` (`poligon/assets/model.h`) daje spośród wierzchołków, których najsilniejszą kością jest trafiona, ten najbliższy punktu, zgięty tak, jak zgina go renderer (`LoadedModel::model` trzyma wierzchołki i ich kości): gdzie dokładnie strzał trafił w skórę.
- Bezwładne ciało (ragdoll: te same bryły jako ciała dynamiczne z połączeniami, `Ragdoll` z Jolt) nie jest zrobione.
- Test: `tests/physics/bone_shapes_test.cpp` (dwie kości, tułów i ręka przesuwana przez klip o metr w bok: promień w dół tam, gdzie ręka zaczyna, trafia szczyt jej kapsuły na 1,750, kość 1; na końcu klipu ten sam promień trafia tułów na 0,950, kość 0, a metr obok znów rękę; brak trafienia bez filtra, z pominiętą postacią albo przy `hit_bone_shapes` fałszywym; bryły idą za obrotem modelu; usuniętych nic nie trafia; najbliższy wierzchołek skóry wychodzi w (1, 1,6, 0), gdzie przeniosła go poza; dwa światy zgadzają się co do bitu). Przykład: `examples/physics/bone_shapes` (idące zwierzę ostrzelane w nogi i tułów).

## Determinizm

- `PhysicsWorld`, który dostaje te same wywołania w tej samej kolejności z tą samą długością kroku, daje wyniki identyczne co do bitu, na tej samej maszynie i tym samym programie. Jolt obiecuje to pod tymi warunkami, a my to sprawdzamy: `physics_test` wykonuje skrypt dwa razy i porównuje `HashState()` w każdym ticku, a testy powtórek gry-zabawki porównują cały zrzut stanu.
- Co to utrzymuje: stały tick; jeden wątek (`JobSystemSingleThreaded`); bryły dodawane i usuwane w kolejności zależnej wyłącznie od stanu gry. W systemie ECS bryłę tworzy się od razu, a nie z odroczonego wywołania, którego kolejność mogłaby się zmieniać.
- `HashState()` to skrót pozycji, obrotu i prędkości każdej bryły i postaci.
- Bez obietnicy: te same wyniki z budowy Debug i Release, z innego kompilatora albo na innej rodzinie procesorów. Jolt ma do tego opcję (około 8% wolniej), której nasza budowa nie włącza.

## W grze z flecs

Wzorcem jest `game/src/toy_world.cpp`:

- `PhysicsWorld` nie jest komponentem. Systemy sięgają po niego przez wskaźnik kontekstu świata flecs (`world.set_ctx(&physics)`).
- Encja z bryłą ma komponent `Body { handle }`.
- Jeden system robi krok świata (`flecs::OnValidate`, po własnych systemach gry z `OnUpdate`); następny kopiuje pozycję, obrót i prędkość ruchomych brył do komponentów. Zrzut stanu świata flecs pokazuje wtedy cały stan gry, razem z fizyką.
- System, który usuwa encję, najpierw usuwa jej bryłę.

## Znane ograniczenia

- Jeszcze bez połączeń (zawiasy, liny), bezwładnych ciał, pojazdów i ciał miękkich; Jolt ma je wszystkie.
- `PhysicsConfig::max_bodies` (domyślnie 16 384) jest ustalane przy tworzeniu świata; pamięć robocza kroku rośnie razem z nim (1 KB na ciało, co najmniej 16 MB). Kolizje strumieniowanego świata (poligon/world/streaming.h) mogą potrzebować więcej: `forest_scene` używa 65 536.
- Bez zdarzeń zderzeń („to dotknęło tamtego”); gra pyta promieniami i o pozycje albo używa wyzwalaczy sceny, które zauważają postacie i ciała dynamiczne po ich środkach ([scene.md](scene.md)).
- Bryła dynamiczna nie może mieć kształtu z siatki trójkątów ani złożonego.
- Bryły wypukłe nie są współdzielone między ciałami: każde `AddConvexHull` buduje własną, patrz „Ile to kosztuje”.
- Świat fizyki sam nic nie rysuje. Edytor pokazuje kolizje encji poziomu (View, colliders, [editor.md](editor.md)); `forest_scene` (klawisz B) rysuje pudełko otaczające każdej bryły jako pełne kolorowe pudło.
- Renderer ma siatki sześcianu, płaszczyzny i kuli (`CreateSphereMesh`), ale nie walca ani kapsuły; przykłady fizyki rysują okrągłe bryły jako pudełka.

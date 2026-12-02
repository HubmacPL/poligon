# Zapis gry

Silnik daje narzędzia, a gra decyduje, co zapisuje (decyzja autora z 2026-12-02). Nie ma slotów, menu zapisu ani zapisu samoczynnego: gra pisze sekcje, które chce, ze swoich danych i z tego, co dają moduły silnika, i czyta je z powrotem.

Nagłówki: `poligon/core/save_file.h` (pliki), `poligon/scene/scene.h` (`SaveEntities`, `ApplyEntities`, `CreateParts`), `poligon/physics/physics.h`, `poligon/world/particles.h`, `poligon/world/trample.h` (`SaveState`, `LoadState`), `poligon/core/game_loop.h` (`first_tick`, `SetNextTick`), `poligon/ecs/state_dump.h` (`LoadWorldStateFromJson`). Przykład: `examples/scene/save_game`. Testy: `save_game_test`, `example_save_game` (pada, jeśli hashe się różnią), `example_scene_play_from_state`, wiersze `play.start state=` w `editor_build_headless`.

## Zapis

```cpp
poligon::SaveFile save;
save.version = 3;                                                   // własny numer formatu gry
save.Set("tick", std::to_string(tick) + "\n");
save.Set("player", scene.SaveEntities({player}, {}));                // gracz z dziećmi
save.Set("coins", scene.SaveEntities(coins, {"Coin"}));             // tylko ten komponent monet
save.Set("physics", physics.SaveState());
save.Set("rain", rain.SaveState());
poligon::WriteSaveFile(poligon::GetUserSaveFolder("Example", "hunt") / "save1.sav", save, error);
```

i z powrotem, na poziom wczytany od nowa:

```cpp
poligon::ReadSaveFile(path, 3, migrations, save, error);            // starsze wersje najpierw podniesione
scene.ApplyEntities(*save.Find("player"), error);
scene.ApplyEntities(*save.Find("coins"), error);
scene.CreateParts();                                                // ciała i postacie, od razu
physics.LoadState(*save.Find("physics"), error);
application.SetNextTick(std::stoll(*save.Find("tick")));            // albo GameLoopConfig::first_tick
```

Robi to `examples/scene/save_game`: 240 ticków bez przerwy, oraz 120 ticków, zapis, świat zrobiony od nowa z poziomu, nałożony zapis, kolejne 120 ticków: ten sam hash stanu i ten sam hash fizyki (wiatrak, którego nie zapisujemy, obraca się według czasu gry, który przywraca tick).

## Pliki

- Plik zapisu to tekst: `poligon-save 1`, `version N` (numer gry), potem `section NAZWA WIERSZE` i dokładnie tyle wierszy. Sekcje zachowują kolejność; wiersz nie zawiera własnego końca wiersza (bajty idą jako base64: `EncodeBase64`, `DecodeBase64`).
- `WriteSaveFile` (i `WriteFileSafely` dla dowolnego pliku) pisze `ŚCIEŻKA.tmp`, zrzuca go na dysk i stawia w miejsce starego pliku (`MoveFileEx` z zastąpieniem i zapisem bez bufora): awaria albo pełny dysk zostawia cały stary plik albo nowy, nigdy połowę.
- `ReadSaveFile(path, current_version, migrations, ...)`: plik starszy od gry jest podnoszony po jednej wersji funkcjami gry (`SaveMigration`, według wersji, od której startują); nowszy, albo bez potrzebnej migracji, to błąd.
- `GetUserSaveFolder(company, game)`: `%APPDATA%\COMPANY\GAME\` (`SDL_GetPrefPath` z SDL), zakładany, gdy go nie ma.

## Encje

- `Scene::SaveEntities(entities, components)` pisze każdą encję tak jak poziom: to, czym różni się od prefabu albo wartości domyślnych, odwołania do encji po ścieżce ([scene.md](scene.md)), dzieci w środku. Encję pod rodzicem sceny poprzedza `parent ŚCIEŻKA`; z `components` wiersz `components A B` i tylko te komponenty, bez dzieci.
- `Scene::ApplyEntities(text)` nakłada to na scenę taką, jaka jest: encja pod ścieżką bloku zmienia się **w miejscu**, więc zachowuje numer, a odwołania do niej zostają. Każdy komponent, który blok wymienia albo daje mu prefab, dostaje wartość prefabu albo domyślną, a potem wiersze bloku (członek o wartości domyślnej nie jest zapisany i wraca jako domyślny); komponent, którego blok nie ma, jest zabierany; dzieci są dopasowywane po nazwie, tworzone, gdy ich brak, i zabierane, gdy blok ich nie ma; to, co zrobił prefab, wraca do wartości prefabu i zmian z bloku. Encja, której scena nie ma, powstaje tam, gdzie mówi ścieżka, z prefabu, jeśli go wymienia. Wiersze wskazujące encje są nakładane, gdy wszystkie już są.
- `Scene::CreateParts()` robi teraz to, co zrobiłby następny tick (miejsca w świecie, ciała, postacie, odtwarzacze animacji), żeby stan fizyki znalazł to, co wymienia.

## Moduły

- **Fizyka** (`PhysicsWorld::SaveState`, `LoadState`): czytelny wiersz na ciało (uchwyt, miejsce, obrót, prędkość, obrót w ruchu, uśpienie) i na postać, potem własny stan Jolt całego świata (ciała z licznikami uśpienia, kontakty, więzy) i każdej postaci, w base64. Do świata zrobionego tak samo (te same ciała w tej samej kolejności, jak robi je ten sam poziom) wraca wszystko i przebieg idzie dalej dokładnie (`WasLastLoadExact`); do innego każde ciało według uchwytu dostaje wartości ze swojego wiersza, a kontakty zaczynają się od nowa; uchwyty, których świat nie ma, są wymieniane (`skipped`).
- **Cząstki** (`ParticleEmitter::SaveState`, `LoadState`): miejsce, początek układu, emitowanie, generator losowy i każda cząstka jako liczby float; ustawienia są gry, podawane ponownie.
- **Wydeptane ścieżki** (`TrampleMap::SaveState`, `LoadState`): miejsce siatki, jej komórki i te zapamiętane poza nią; mapa innego rozmiaru jest odrzucana.
- **Animacja**: `AnimationPlayer::GetState` i `SetState` ([animation.md](animation.md)); `Animator` sceny to komponent i zapisuje się z encją.
- **Tick i czas gry**: `GameLoopConfig::first_tick` (przebieg zaczynający się od ticku N: `TickInfo::tick_index` i `time_seconds` liczą od niego), `GameLoop::SetNextTick` i `Application::SetNextTick` (gra wczytująca zapis w trakcie). Wejście idzie za tym ([input.md](input.md), `first_tick` w nagraniach). Nie w trakcie nagrywania albo odtwarzania wejścia: ich ticki muszą iść po kolei.

## Cały stan, do weryfikacji

- `LoadWorldStateFromJson(world, json)` wczytuje zrzut stanu ([ecs.md](ecs.md)): encje gry są usuwane, encje zrzutu powstają z tymi samymi numerami, generacjami, nazwami, rodzicami i wartościami, singletony są ustawiane. W tym samym programie świat daje potem ten sam zrzut co do bajtu (`save_game_test`).
- **Graj od tego miejsca**: `--load-state PLIK.json` (zrzut z `--dump-state`) nakłada go na poziom, gdy ten jest wczytany, a `--first-tick N` każe przebiegowi iść dalej od ticku N; z `--replay` całego nagrania wejście idzie tak jak wtedy. W edytorze `play.start state=PLIK first_tick=N`. To, co scena trzyma obok świata (ciała, postacie, głosy), powstaje znowu z komponentów w następnym ticku (`LoadGameStateDump`).

## Uproszczenia (nazwane)

- Granie od tego miejsca zaczyna fizykę od nowa z komponentów: ciała i postacie tam, gdzie są ich komponenty, z prędkościami, które mają; kontakty i uśpienie zaczynają się od nowa, więc przebieg ze zrzutu jest bliski przebiegowi, który go zapisał, ale nie ten sam. Zapis gry z `PhysicsWorld::SaveState` jest dokładny.
- `ApplyEntities` nie zmienia prefabu encji (błąd) i nie odtwarza części zrobionej przez prefab, której brakuje w scenie.
- Encje tworzone przez zapis dostają kolejne wolne numery, które mogą różnić się od nadanych w zapisanym przebiegu; hash stanu jest wtedy ten sam tylko, gdy gra tworzy i usuwa encje w tej samej kolejności (przykład żadnych nie tworzy).
- Ciało albo postać, którą encja z zapisu dostaje po `CreateParts`, ma kolejny wolny uchwyt: fizyka wraca dokładnie tylko wtedy, gdy ciała powstają w tej samej kolejności co w zapisanym przebiegu.
- Po `first_tick` N `WasPressed` akcji trzymanej w N jest prawdą w N (tick wcześniejszy nie jest znany).
- Zapis i wczytanie są na głównym wątku, między tickami; nic nie jest pisane w tle.
- `GetUserSaveFolder` nie jest wołany przez test (założyłby folder w profilu użytkownika).

# Save games

The engine gives the tools; the game decides what it saves (the author's decision of 2026-12-02). There are no slots, no save menu and no saving by itself: a game writes the sections it wants, from its own data and from what the engine's modules give it, and reads them back.

Headers: `poligon/core/save_file.h` (files), `poligon/scene/scene.h` (`SaveEntities`, `ApplyEntities`, `CreateParts`), `poligon/physics/physics.h`, `poligon/world/particles.h`, `poligon/world/trample.h` (`SaveState`, `LoadState`), `poligon/core/game_loop.h` (`first_tick`, `SetNextTick`), `poligon/ecs/state_dump.h` (`LoadWorldStateFromJson`). Example: `examples/scene/save_game`. Tests: `save_game_test`, `example_save_game` (fails unless the hashes match), `example_scene_play_from_state`, the `play.start state=` lines of `editor_build_headless`.

## A save

```cpp
poligon::SaveFile save;
save.version = 3;                                                   // the game's own format number
save.Set("tick", std::to_string(tick) + "\n");
save.Set("player", scene.SaveEntities({player}, {}));                // the player with its children
save.Set("coins", scene.SaveEntities(coins, {"Coin"}));             // only that component of the coins
save.Set("physics", physics.SaveState());
save.Set("rain", rain.SaveState());
poligon::WriteSaveFile(poligon::GetUserSaveFolder("Example", "hunt") / "save1.sav", save, error);
```

and back, into the level loaded anew:

```cpp
poligon::ReadSaveFile(path, 3, migrations, save, error);            // older versions brought up first
scene.ApplyEntities(*save.Find("player"), error);
scene.ApplyEntities(*save.Find("coins"), error);
scene.CreateParts();                                                // bodies and characters, now
physics.LoadState(*save.Find("physics"), error);
application.SetNextTick(std::stoll(*save.Find("tick")));            // or GameLoopConfig::first_tick
```

`examples/scene/save_game` does this: 240 ticks without a break, and 120 ticks, a save, a world made anew from the level, the save put on it, 120 ticks more: the same state hash and the same physics hash (the windmill, which is not saved, turns by game time, which the tick brings back).

## Files

- A save file is text: `poligon-save 1`, `version N` (the game's number), then `section NAME LINES` followed by exactly that many lines. Sections keep their order; a line holds no line break of its own (bytes go as base64: `EncodeBase64`, `DecodeBase64`).
- `WriteSaveFile` (and `WriteFileSafely` for any file) writes `PATH.tmp`, flushes it to the disk and puts it in the old file's place (`MoveFileEx` with replace and write-through): a crash or a full disk leaves the old file whole or the new one, never half of one.
- `ReadSaveFile(path, current_version, migrations, ...)`: a file older than the game is brought up one version at a time by the game's functions (`SaveMigration`, keyed by the version they start from); a newer one, or one without the migration it needs, is an error.
- `GetUserSaveFolder(company, game)`: `%APPDATA%\COMPANY\GAME\` (SDL's `SDL_GetPrefPath`), made when missing.

## Entities

- `Scene::SaveEntities(entities, components)` writes each entity as a level does: what differs from its prefab or the defaults, references to entities by path ([scene.md](scene.md)), its children inside. One under a scene parent is preceded by `parent PATH`; with `components`, a line `components A B` and only those components, no children.
- `Scene::ApplyEntities(text)` puts it onto the scene as it is: an entity at the block's path is changed **in place**, so it keeps its number and references to it stay. Every component the block names or its prefab gives it is set to the prefab's value or the default and then to the block's lines (a member at its default is not written, and comes back as the default); a component the block does not have is taken away; children are matched by name, made when missing and taken away when the block has none; what its prefab made goes back to the prefab's values and the block's changes. An entity the scene does not have is made where its path says, from its prefab when it names one. Lines that point at entities are put on once all are there.
- `Scene::CreateParts()` makes now what the next tick would make (world places, bodies, characters, animation players), so that the physics state finds what it names.

## Modules

- **Physics** (`PhysicsWorld::SaveState`, `LoadState`): a readable line per body (handle, place, rotation, velocity, spin, asleep) and per character, then Jolt's own state of the whole world (bodies with their sleep timers, contacts, constraints) and of each character, in base64. Into a world made the same way (the same bodies in the same order, as the same level makes them) all of it comes back and the run goes on exactly (`WasLastLoadExact`); into another one, each body by its handle gets its line's values and contacts start anew; handles the world has not got are listed (`skipped`).
- **Particles** (`ParticleEmitter::SaveState`, `LoadState`): place, origin, emitting, the random generator and every particle as floats; the settings are the game's, given again.
- **Trampled paths** (`TrampleMap::SaveState`, `LoadState`): the grid's place, its cells and those remembered outside it; a map of another size is refused.
- **Animation**: `AnimationPlayer::GetState` and `SetState` ([animation.md](animation.md)); the scene's `Animator` is a component and is saved with its entity.
- **Tick and game time**: `GameLoopConfig::first_tick` (a run that begins at tick N: `TickInfo::tick_index` and `time_seconds` count from it), `GameLoop::SetNextTick` and `Application::SetNextTick` (a game loading a save while it runs). The input follows ([input.md](input.md), `first_tick` in recordings). Not while recording or replaying input: their ticks must go on in order.

## The whole state, for verification

- `LoadWorldStateFromJson(world, json)` puts a state dump ([ecs.md](ecs.md)) back: the game's entities are deleted, the dump's are made with the same ids, generations, names, parents and values, and singletons are set. In the same program the world then dumps to the same text, byte for byte (`save_game_test`).
- **Play from here**: `--load-state FILE.json` (a dump of `--dump-state`) puts it on the level once it is loaded, and `--first-tick N` makes the run go on at tick N; with `--replay` of the whole recording the input goes on as it was. In the editor `play.start state=FILE first_tick=N`. What the scene keeps beside the world (bodies, characters, voices) is made again from the components at the next tick (`LoadGameStateDump`).

## Simplifications (named)

- Play from here starts the physics anew from the components: bodies and characters where their components are, at the velocities they hold; contacts and sleeping begin again, so a run from a dump is close to, not the same as, the run that wrote it. A save game with `PhysicsWorld::SaveState` is exact.
- `ApplyEntities` cannot change an entity's prefab (an error), and does not make again a part a prefab made that is missing from the scene.
- Entities a save makes get the next free numbers, which may differ from those the saved run gave them; the state hash is then the same only when the game makes and deletes entities in the same order (the example makes none).
- A body or character a save's entity gets after `CreateParts` has the next free handle: physics comes back exactly only when the bodies are made in the same order as in the saved run.
- After `first_tick` N, `WasPressed` of an action held at N is true at N (the tick before is not known).
- Saving and loading are on the main thread, between ticks; nothing is written in the background.
- `GetUserSaveFolder` is not called by a test (it would make a folder in the user's profile).

# Sound

State (2026-11-16): **built** for gap 50 of the theHunter Classic port: sounds from WAV and OGG files, played plainly or from a place in the world, a listener at the camera, distance, sides, the delay of sound over distance, and mixing into memory for programs and tests without a sound card. Library: SDL3_mixer 3.2.4 (zlib, from vcpkg, `sdl3-mixer` without features: WAV and OGG through its own stb_vorbis), approved by the author on 2026-11-16 over miniaudio, whose licence (Unlicense or MIT-0) is not on the list. It sits in the `audio` area (`poligon_audio`, on `core` only); its types stay in `engine/src/audio/audio.cpp`.

## Use

```cpp
#include "poligon/audio/audio.h"

poligon::AudioSystem audio;                                   // the default output device
std::vector<std::uint8_t> bytes;
library.ReadFile("sounds/rifle_243.ogg", bytes);              // a "sound" asset, cooked
const poligon::SoundHandle rifle = audio.LoadSoundFromMemory(bytes.data(), bytes.size(), error);

poligon::PlaySettings shot;
shot.positional = true;
shot.position = muzzle;                                       // world position (double)
shot.delay_by_distance = true;                                // heard as late as sound travels
audio.Play(rifle, shot);

// every tick, with game time:
audio.SetListener(camera.position, camera_forward);
audio.Update(tick_seconds);
```

- `AudioSystem(AudioConfig)`: `use_device` (default true) plays through the default output device; without one (a computer with no sound card, or `use_device` false) it mixes into memory, where `Generate(stereo, frames)` reads it, and everything else works the same. `HasDevice()` tells which.
- `LoadSound(path)` and `LoadSoundFromMemory(data, size)`: WAV or OGG, decoded into memory at once (short game sounds; music would want streaming, which SDL_mixer has and this does not use yet). `GetSoundDuration`.
- `Play(sound, PlaySettings)` gives a `VoiceHandle`: `volume`, `loop`, and for a sound in the world `positional`, `position`, `reference_distance` (full volume up to it, default 1 m), `max_distance` (silent beyond it, default 800 m, the game's range for shots) and `delay_by_distance`. `Stop(voice, fade_seconds)`, `IsPlaying`, `SetVoicePosition`, `SetVoiceVolume`, `SetMasterVolume`.
- Distance: volume times `reference_distance / distance` beyond the reference distance (OpenAL's inverse distance, clamped), 0 beyond `max_distance`. SDL_mixer's own positioning is used for the side only: it is given the direction from the listener, at most 1 unit long, so that its own attenuation (the same model from 1 unit) stays out, and ours, in meters, decides. Stereo: a sound straight to one side is in that channel only (its panning, VBAP).
- The delay: the distance when `Play` is called, divided by `kSpeedOfSound` (343 m/s), counted down by `Update`'s time; the voice starts in the first `Update` after it, so to a tick. No Doppler effect.
- Sound is not part of a game's state: not in the state hash, never read back. It is driven by the game's calls, like drawing.
- Asset list: `sound NAME` with `source FILE.wav` or `FILE.ogg` (its only setting) is checked (the file's first bytes) and copied as `NAME.wav` or `NAME.ogg` into the cooked folder and the archive; the game reads it with `AssetLibrary::ReadFile` and loads it from memory. The assets area does not know the audio area.

## Tests and examples

- `tests/audio/audio_test.cpp` (into memory: a 440 Hz tone plain is equal in both channels, 0.345; from 5 m to the left 0.069 in the left channel and nothing in the right, on the right the other way, swapped by a half turn of the listener; from 20 m 0.250 of 5 m's; beyond `max_distance` silent; from 343 m with the delay silent for 59 ticks and heard after a second; a loop plays past its length, a stop silences it, a sound ends by itself; loading from memory; cooked from the asset list and read back by name; an `AudioSystem` asked for a device works with or without one).
- `examples/audio/sound` writes `example_sound.wav`: a far shot heard a second late from the left, a bird on the right, the listener turning round.

## Not done

- Streaming long sounds (music, ambience longer than a few seconds), reverb and occlusion by terrain, Doppler, cones, groups and buses. SDL_mixer has streaming and groups; the rest would need more of our own or another library.
- Reading the port's game's FMOD banks is the port's business, not the engine's.

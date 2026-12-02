# Sound

State: **built**: sounds from WAV and OGG files, played plainly or from a place in the world, a listener at the camera, distance, sides, the delay of sound over distance, long sounds streamed while they play, groups with volumes of their own, pitch changed while a sound plays, and mixing into memory for programs and tests without a sound card. Library: SDL3_mixer 3.2.4 (zlib, from vcpkg, `sdl3-mixer` without features: WAV and OGG through its own stb_vorbis), approved by the author on 2026-11-16 over miniaudio, whose licence (Unlicense or MIT-0) is not on the list. It sits in the `audio` area (`poligon_audio`, on `core` only); its types stay in `engine/src/audio/audio.cpp`.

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
- `LoadSound(path)` and `LoadSoundFromMemory(data, size)`: WAV or OGG, decoded into memory at once (short game sounds). `GetSoundDuration`.
- **Long sounds** (music, ambience, recordings of minutes): `LoadStreamedSound(path)`, or `LoadStreamedSound(path, offset, size)` for a part of a file, which is how a cooked sound lies in an archive (`AssetLibrary::FindFileOnDisk(name, path, offset, size)` tells where; in a cooked folder it is a file of its own). Loading reads only the beginning (kind, format, length); every voice that plays it reads the file a little ahead of where it is and decodes as it goes (SDL_mixer's `MIX_SetTrackIOStream`, through a stream of our own over the part of the file). A 60 s tone has read 97 kB of its 5.8 MB after 1 s of playing, and nothing of it is decoded in memory (`audio_mixing_test`). The file must stay while the sound is loaded. `IsStreamed`.
- **Groups**: `PlaySettings::group` is `SoundGroup::Effects` (default), `Music`, `Ambience` or `Interface`. `SetGroupVolume(group, volume)` multiplies its voices under `SetMasterVolume` (a game's sound settings); `SetGroupPaused(group, true)` stops them where they are, distance delays too, until it goes on (a pause menu stops the world and keeps its own sounds). SDL_mixer has no lasting volume of a group (its `MIX_Group` only hands over the group's mixed samples, its tags set the tracks' gains once), so the group's volume is multiplied into each voice's gain by us, with the distance.
- **Pitch**: `PlaySettings::pitch` (0.01 to 100, 1 as recorded) and `SetVoicePitch(voice, pitch)` while it plays (a variometer, an engine): SDL_mixer's frequency ratio, so height and speed change together (2 is an octave higher and twice as fast). `fade_in_seconds` rises from silence.
- `GetStats()`: voices, bytes decoded in memory, bytes read from streamed files.
- `Play(sound, PlaySettings)` gives a `VoiceHandle`: `volume`, `loop`, `group`, `pitch`, `fade_in_seconds`, and for a sound in the world `positional`, `position`, `reference_distance` (full volume up to it, default 1 m), `max_distance` (silent beyond it, default 800 m) and `delay_by_distance`. `Stop(voice, fade_seconds)`, `IsPlaying` (also while paused), `SetVoicePosition`, `SetVoiceVolume`, `SetVoicePitch`, `SetMasterVolume`.
- Distance: volume times `reference_distance / distance` beyond the reference distance (OpenAL's inverse distance, clamped), 0 beyond `max_distance`. SDL_mixer's own positioning is used for the side only: it is given the direction from the listener, at most 1 unit long, so that its own attenuation (the same model from 1 unit) stays out, and ours, in meters, decides. Stereo: a sound straight to one side is in that channel only (its panning, VBAP).
- The delay: the distance when `Play` is called, divided by `kSpeedOfSound` (343 m/s), counted down by `Update`'s time; the voice starts in the first `Update` after it, so to a tick. No Doppler effect.
- Sound is not part of a game's state: not in the state hash, never read back. It is driven by the game's calls, like drawing.
- Asset list: `sound NAME` with `source FILE.wav` or `FILE.ogg` (its only setting) is checked (the file's first bytes) and copied as `NAME.wav` or `NAME.ogg` into the cooked folder and the archive; the game reads it with `AssetLibrary::ReadFile` and loads it from memory. The assets area does not know the audio area.

## Tests and examples

- `tests/audio/audio_test.cpp` (into memory: a 440 Hz tone plain is equal in both channels, 0.345; from 5 m to the left 0.069 in the left channel and nothing in the right, on the right the other way, swapped by a half turn of the listener; from 20 m 0.250 of 5 m's; beyond `max_distance` silent; from 343 m with the delay silent for 59 ticks and heard after a second; a loop plays past its length, a stop silences it, a sound ends by itself; loading from memory; cooked from the asset list and read back by name; an `AudioSystem` asked for a device works with or without one).
- `tests/audio/audio_mixing_test.cpp`: a streamed 60 s tone is the decoded one sample for sample, from a file of its own and from a part of a bigger file, and after 1 s has read 97 kB of 5.8 MB and decoded nothing; a streamed sound loops, plays twice at once, also at another sample rate and pitch; a missing file and a part that is no sound are errors; the music group at 0.5 and the master at 0.5 give a quarter, other groups stay; a paused group is silent, keeps its voices and goes on, a delayed voice waits while it is paused; pitch 2 plays 440 Hz at 880 Hz, changed to 0.5 while playing at 220 Hz; a fade-in rises from silence; a sound cooked and packed is found in the archive and streamed out of it. `scene_model_test` (both backends): a `SoundSource` streamed in the music group plays, the group's volume takes it away, and its group, pitch and streaming are written back.
- `examples/audio/sound` writes `example_sound.wav`: a far shot heard a second late from the left, a bird on the right, the listener turning round. `examples/audio/music` writes `example_music.wav`: streamed music fading in, turned down to a quarter half way, and a variometer's beep rising an octave for every 4 m/s of climb.

## Not done

- Reverb and occlusion by terrain, Doppler, cones, effects on a group (a filter, a compressor), pitch without a change of speed. SDL_mixer has none of these; they would need more of our own or another library.
- A streamed sound is read from a file on disk; one inside a compressed or encrypted container would need it unpacked first (our archive stores files as they are).

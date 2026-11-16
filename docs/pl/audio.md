# Dźwięk

Stan (2026-11-16): **zbudowany** pod lukę 50 portu theHunter Classic: dźwięki z plików WAV i OGG, grane zwyczajnie albo z miejsca w świecie, słuchacz przy kamerze, odległość, strony, opóźnienie dźwięku z odległością i miksowanie do pamięci dla programów i testów bez karty dźwiękowej. Biblioteka: SDL3_mixer 3.2.4 (zlib, z vcpkg, `sdl3-mixer` bez funkcji: WAV i OGG przez własne stb_vorbis), zatwierdzona przez autora 2026-11-16 zamiast miniaudio, którego licencji (Unlicense albo MIT-0) nie ma na liście. Leży w obszarze `audio` (`poligon_audio`, tylko na `core`); jej typy zostają w `engine/src/audio/audio.cpp`.

## Użycie

```cpp
#include "poligon/audio/audio.h"

poligon::AudioSystem audio;                                   // domyślne urządzenie wyjściowe
std::vector<std::uint8_t> bytes;
library.ReadFile("sounds/rifle_243.ogg", bytes);              // asset "sound", ugotowany
const poligon::SoundHandle rifle = audio.LoadSoundFromMemory(bytes.data(), bytes.size(), error);

poligon::PlaySettings shot;
shot.positional = true;
shot.position = muzzle;                                       // położenie w świecie (double)
shot.delay_by_distance = true;                                // słychać tak późno, jak idzie dźwięk
audio.Play(rifle, shot);

// w każdym tyknięciu, z czasem gry:
audio.SetListener(camera.position, camera_forward);
audio.Update(tick_seconds);
```

- `AudioSystem(AudioConfig)`: `use_device` (domyślnie prawda) gra przez domyślne urządzenie wyjściowe; bez niego (komputer bez karty dźwiękowej albo `use_device` fałsz) miksuje do pamięci, skąd czyta `Generate(stereo, frames)`, a wszystko inne działa tak samo. `HasDevice()` mówi, które.
- `LoadSound(path)` i `LoadSoundFromMemory(data, size)`: WAV albo OGG, dekodowany od razu do pamięci (krótkie dźwięki gry; muzyka chciałaby strumieniowania, które SDL_mixer ma, a to jeszcze z niego nie korzysta). `GetSoundDuration`.
- `Play(sound, PlaySettings)` daje `VoiceHandle`: `volume`, `loop`, a dla dźwięku w świecie `positional`, `position`, `reference_distance` (pełna głośność do niej, domyślnie 1 m), `max_distance` (cisza dalej, domyślnie 800 m, zasięg strzałów w grze) i `delay_by_distance`. `Stop(voice, fade_seconds)`, `IsPlaying`, `SetVoicePosition`, `SetVoiceVolume`, `SetMasterVolume`.
- Odległość: głośność razy `reference_distance / odległość` dalej niż odległość odniesienia (odwrotność odległości z OpenAL, przycięta), 0 dalej niż `max_distance`. Własne pozycjonowanie SDL_mixer służy tylko do strony: dostaje kierunek od słuchacza o długości najwyżej 1 jednostki, żeby jego własne tłumienie (ten sam model od 1 jednostki) się nie wtrącało, a decydowało nasze, w metrach. Stereo: dźwięk wprost z boku jest tylko w tym kanale (jego panorama, VBAP).
- Opóźnienie: odległość w chwili `Play` podzielona przez `kSpeedOfSound` (343 m/s), odliczana czasem `Update`; głos zaczyna się w pierwszym `Update` po niej, więc z dokładnością do tyknięcia. Bez efektu Dopplera.
- Dźwięk nie jest częścią stanu gry: nie ma go w hashu stanu i nigdy nie jest czytany z powrotem. Prowadzą go wywołania gry, jak rysowanie.
- Lista assetów: `sound NAME` z `source FILE.wav` albo `FILE.ogg` (jedyne ustawienie) jest sprawdzany (pierwsze bajty pliku) i kopiowany jako `NAME.wav` albo `NAME.ogg` do folderu ugotowanych i do archiwum; gra czyta go przez `AssetLibrary::ReadFile` i wczytuje z pamięci. Obszar assetów nie zna obszaru audio.

## Testy i przykłady

- `tests/audio/audio_test.cpp` (do pamięci: ton 440 Hz grany zwyczajnie jest równy w obu kanałach, 0,345; z 5 m po lewej 0,069 w lewym kanale i nic w prawym, po prawej na odwrót, zamienione półobrotem słuchacza; z 20 m 0,250 tego z 5 m; dalej niż `max_distance` cisza; z 343 m z opóźnieniem cisza przez 59 tyknięć i słychać po sekundzie; pętla gra dłużej niż jej długość, zatrzymanie ją wycisza, dźwięk kończy się sam; wczytanie z pamięci; ugotowany z listy assetów i odczytany po nazwie; `AudioSystem` proszący o urządzenie działa z nim i bez niego).
- `examples/audio/sound` zapisuje `example_sound.wav`: daleki strzał słyszany sekundę później z lewej, ptak po prawej, słuchacz się obraca.

## Czego nie ma

- Strumieniowanie długich dźwięków (muzyka, tło dłuższe niż kilka sekund), pogłos i zasłanianie przez teren, Doppler, stożki, grupy i szyny. SDL_mixer ma strumieniowanie i grupy; reszta wymagałaby więcej własnego kodu albo innej biblioteki.
- Czytanie banków FMOD gry portu jest sprawą portu, nie silnika.

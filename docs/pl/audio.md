# Dźwięk

Stan: **zbudowany**: dźwięki z plików WAV i OGG, grane zwyczajnie albo z miejsca w świecie, słuchacz przy kamerze, odległość, strony, opóźnienie dźwięku z odległością, długie dźwięki strumieniowane w trakcie grania, grupy z własną głośnością, wysokość tonu zmieniana w trakcie grania i miksowanie do pamięci dla programów i testów bez karty dźwiękowej. Biblioteka: SDL3_mixer 3.2.4 (zlib, z vcpkg, `sdl3-mixer` bez funkcji: WAV i OGG przez własne stb_vorbis), zatwierdzona przez autora 2026-11-16 zamiast miniaudio, którego licencji (Unlicense albo MIT-0) nie ma na liście. Leży w obszarze `audio` (`poligon_audio`, tylko na `core`); jej typy zostają w `engine/src/audio/audio.cpp`.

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
- `LoadSound(path)` i `LoadSoundFromMemory(data, size)`: WAV albo OGG, dekodowany od razu do pamięci (krótkie dźwięki gry). `GetSoundDuration`.
- **Długie dźwięki** (muzyka, tło, nagrania wielominutowe): `LoadStreamedSound(path)` albo `LoadStreamedSound(path, offset, size)` dla części pliku, bo tak leży ugotowany dźwięk w archiwum (`AssetLibrary::FindFileOnDisk(name, path, offset, size)` mówi gdzie; w ugotowanym folderze to osobny plik). Wczytanie czyta tylko początek (rodzaj, format, długość); każdy głos, który go gra, czyta plik trochę przed miejscem, w którym jest, i dekoduje na bieżąco (`MIX_SetTrackIOStream` z SDL_mixer, przez nasz własny strumień po części pliku). Ton 60 s po 1 s grania przeczytał 97 kB z 5,8 MB i nic z niego nie jest zdekodowane w pamięci (`audio_mixing_test`). Plik musi zostać na miejscu, póki dźwięk jest wczytany. `IsStreamed`.
- **Grupy**: `PlaySettings::group` to `SoundGroup::Effects` (domyślnie), `Music`, `Ambience` albo `Interface`. `SetGroupVolume(group, volume)` mnoży głosy grupy pod `SetMasterVolume` (ustawienia dźwięku gry); `SetGroupPaused(group, true)` zatrzymuje je tam, gdzie są, także opóźnienia z odległości, aż grupa ruszy (menu pauzy zatrzymuje świat, a swoje dźwięki zostawia). SDL_mixer nie ma trwałej głośności grupy (jego `MIX_Group` tylko oddaje zmiksowane próbki grupy, a tagi ustawiają wzmocnienie ścieżek jednorazowo), więc głośność grupy mnożymy sami do wzmocnienia każdego głosu, razem z odległością.
- **Wysokość tonu**: `PlaySettings::pitch` (0,01 do 100, 1 jak nagrano) i `SetVoicePitch(voice, pitch)` w trakcie grania (wariometr, silnik): współczynnik częstotliwości SDL_mixer, więc wysokość i tempo zmieniają się razem (2 to oktawa wyżej i dwa razy szybciej). `fade_in_seconds` narasta od ciszy.
- `GetStats()`: głosy, bajty zdekodowane w pamięci, bajty przeczytane z plików strumieniowanych.
- `Play(sound, PlaySettings)` daje `VoiceHandle`: `volume`, `loop`, `group`, `pitch`, `fade_in_seconds`, a dla dźwięku w świecie `positional`, `position`, `reference_distance` (pełna głośność do niej, domyślnie 1 m), `max_distance` (cisza dalej, domyślnie 800 m) i `delay_by_distance`. `Stop(voice, fade_seconds)`, `IsPlaying` (także w pauzie), `SetVoicePosition`, `SetVoiceVolume`, `SetVoicePitch`, `SetMasterVolume`.
- Odległość: głośność razy `reference_distance / odległość` dalej niż odległość odniesienia (odwrotność odległości z OpenAL, przycięta), 0 dalej niż `max_distance`. Własne pozycjonowanie SDL_mixer służy tylko do strony: dostaje kierunek od słuchacza o długości najwyżej 1 jednostki, żeby jego własne tłumienie (ten sam model od 1 jednostki) się nie wtrącało, a decydowało nasze, w metrach. Stereo: dźwięk wprost z boku jest tylko w tym kanale (jego panorama, VBAP).
- Opóźnienie: odległość w chwili `Play` podzielona przez `kSpeedOfSound` (343 m/s), odliczana czasem `Update`; głos zaczyna się w pierwszym `Update` po niej, więc z dokładnością do tyknięcia. Bez efektu Dopplera.
- Dźwięk nie jest częścią stanu gry: nie ma go w hashu stanu i nigdy nie jest czytany z powrotem. Prowadzą go wywołania gry, jak rysowanie.
- Lista assetów: `sound NAME` z `source FILE.wav` albo `FILE.ogg` (jedyne ustawienie) jest sprawdzany (pierwsze bajty pliku) i kopiowany jako `NAME.wav` albo `NAME.ogg` do folderu ugotowanych i do archiwum; gra czyta go przez `AssetLibrary::ReadFile` i wczytuje z pamięci. Obszar assetów nie zna obszaru audio.

## Testy i przykłady

- `tests/audio/audio_test.cpp` (do pamięci: ton 440 Hz grany zwyczajnie jest równy w obu kanałach, 0,345; z 5 m po lewej 0,069 w lewym kanale i nic w prawym, po prawej na odwrót, zamienione półobrotem słuchacza; z 20 m 0,250 tego z 5 m; dalej niż `max_distance` cisza; z 343 m z opóźnieniem cisza przez 59 tyknięć i słychać po sekundzie; pętla gra dłużej niż jej długość, zatrzymanie ją wycisza, dźwięk kończy się sam; wczytanie z pamięci; ugotowany z listy assetów i odczytany po nazwie; `AudioSystem` proszący o urządzenie działa z nim i bez niego).
- `tests/audio/audio_mixing_test.cpp`: strumieniowany ton 60 s jest próbka w próbkę tym zdekodowanym, z osobnego pliku i z części większego pliku, a po 1 s przeczytał 97 kB z 5,8 MB i nic nie zdekodował; strumieniowany dźwięk się zapętla, gra dwa razy naraz, także przy innej częstotliwości próbkowania i wysokości tonu; brak pliku i część, która nie jest dźwiękiem, to błędy; grupa muzyki na 0,5 i główna głośność na 0,5 dają ćwierć, inne grupy zostają; grupa w pauzie milczy, zachowuje głosy i rusza dalej, opóźniony głos czeka, póki jest w pauzie; pitch 2 gra 440 Hz jako 880 Hz, zmieniony w trakcie na 0,5 jako 220 Hz; narastanie zaczyna od ciszy; dźwięk ugotowany i spakowany jest znajdowany w archiwum i z niego strumieniowany. `scene_model_test` (oba backendy): `SoundSource` strumieniowany w grupie muzyki gra, głośność grupy go zabiera, a jego grupa, wysokość i strumieniowanie są zapisywane z powrotem.
- `examples/audio/sound` zapisuje `example_sound.wav`: daleki strzał słyszany sekundę później z lewej, ptak po prawej, słuchacz się obraca. `examples/audio/music` zapisuje `example_music.wav`: strumieniowana muzyka narastająca od ciszy, ściszona w połowie do ćwierci, i pisk wariometru o oktawę wyżej na każde 4 m/s wznoszenia.

## Czego nie ma

- Pogłos i zasłanianie przez teren, Doppler, stożki, efekty na grupie (filtr, kompresor), zmiana wysokości bez zmiany tempa. SDL_mixer tego nie ma; wymagałoby to więcej własnego kodu albo innej biblioteki.
- Dźwięk strumieniowany jest czytany z pliku na dysku; taki w skompresowanym albo zaszyfrowanym kontenerze trzeba by najpierw rozpakować (nasze archiwum trzyma pliki takie, jakie są).

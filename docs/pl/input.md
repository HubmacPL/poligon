# Wejście, nagrywanie i odtwarzanie

Nagłówek: `poligon/core/input.h`. Przykłady: `examples/core/input`, `examples/core/gamepad`. Testy: `input_test`, `gamepad_test`. Wzorzec w grze: `SetUpToyInput` i `UpdatePlayerInput` w `game/src/toy_world.cpp`.

## Model

- Gra nie czyta klawiatury ani myszy. Czyta **akcje**: nazwane liczby, po jednej wartości na tick (przycisk to 0 lub 1, oś to dowolna liczba).
- **Wiązania** zamieniają urządzenia na akcje: `BindKey(akcja, klawisz, wartość)` (klawisze: litery, cyfry, strzałki, Space, Enter, Tab, Backspace, lewe Shift, Control i Alt, F1 do F12, Escape), `BindMouseButton`, `BindMouseMotion`, `BindMousePosition` (gdzie jest kursor w oknie, w pikselach: wskaźnik menu), `BindMouseWheel` (ząbki od poprzedniego ticku), a dla kontrolerów `BindGamepadButton`, `BindGamepadAxis`, `BindJoystickButton`, `BindJoystickAxis`, `BindJoystickHat` (niżej). Dwa klawisze z +1 i -1 na tej samej akcji dają oś. Wartości wiązań się sumują, więc grę obowiązuje ewentualne ograniczenie zakresu.
- Źródło wartości wybiera się raz na przebieg: prawdziwe urządzenia (`UseLiveDevices`), stan podany ręcznie (`UseManualDevices` + `SetDeviceState`, dla testów), nagranie (`StartReplay`) albo nic (wszystko 0).
- `GameLoopConfig::input = &input` sprawia, że pętla woła `AdvanceTick` przed każdym `FixedUpdate`.
- Odczyt: `GetValue`, `IsDown` (powyżej 0,5), `WasPressed` i `WasReleased` (tylko w ticku zmiany).

## Pady i joysticki

Przez API padów i joysticków SDL3; nic nie trzeba ustawiać, gra tylko wiąże.

- **Pad** (gamepad) to urządzenie, dla którego SDL ma mapowanie (Xbox, PlayStation, Switch i wiele innych): przyciski według położenia (`South` to A na padzie Xboxa i krzyżyk na PlayStation; `East`, `West`, `North`, `Back`, `Guide`, `Start`, `LeftStick`, `RightStick`, `LeftShoulder`, `RightShoulder`, `DpadUp` ... `DpadRight`) i osie `LeftX`, `LeftY`, `RightX`, `RightY` (od -1 do 1, **y w dół** jak u myszy: gałka pchnięta do przodu to -1), `LeftTrigger`, `RightTrigger` (od 0 do 1).
- **Joystick** to każdy inny kontroler: drążek lotniczy, przepustnica, orczyk (pedały), kierownica. Jego osie (0 do 7, każda od -1 do 1; przepustnica i pedał też, gra przesuwa zakres, jeśli chce od 0 do 1), przyciski (0 do 31) i hatki (0 do 3, mały krzyżyk na drążku: `Up`, `Right`, `Down`, `Left`, po skosie dwa naraz) są ponumerowane tak, jak podaje je urządzenie. SDL 3.4.18 czyta je wszystkie; odróżnia drążek lotniczy, przepustnicę i kierownicę (`SDL_GetJoystickType`), orczyk nie ma własnego typu. `ReadInputDevices().joysticks[N]` i `poligon editor-command keys.devices` podają nazwę każdego, jego model (`guid`, 32 cyfry szesnastkowe, ten sam dla każdego egzemplarza modelu) i liczbę osi, przycisków i hatek.
- **Kilka urządzeń naraz**: do 4 padów i 4 joysticków, każdy w gnieździe (0 do 3) w kolejności znalezienia; gniazdo zwolnione przez urządzenie, które zniknęło, dostaje następne. Wiązanie przyjmuje `ControllerBindingOptions`: `device` (gniazdo; -1, domyślnie, to dowolne), `joystick_guid` (tylko ten model, więc drążek, przepustnica i orczyk wiążą się według tego, czym są, niezależnie od gniazd), `dead_zone`. Przy dowolnym urządzeniu przycisk liczy się, gdy jest wciśnięty na którymkolwiek, a oś bierze urządzenie wychylone najdalej (drugi pad leżący na stole niczego nie zabiera).
- **Martwa strefa** (dead zone): to, co jest bliżej środka, liczy się jako 0, a reszta jest rozłożona znów na 0 do 1, więc na jej brzegu nie ma skoku. U gałki jest kołem na obu jej osiach (skos nie jest wycinany w krzyż), domyślnie 0,15; u spustu 0,05; oś joysticka domyślnie jej nie ma (drążki lotnicze są dokładne; zużytemu daje się ją w przypisaniach).
- Urządzenia są czytane razem z klawiaturą i myszą raz na tick, po `ProcessPlatformEvents`. Urządzenie podłączone albo odłączone w trakcie gry jest znajdowane albo puszczane w następnym ticku (jego akcje spadają do 0).
- W testach: `InputDeviceState::gamepads` i `joysticks` przy urządzeniach ręcznych, jak klawisze. `gamepad_test` steruje też wirtualnymi urządzeniami samego SDL (pad i drążek lotniczy z hatką), które SDL czyta tak jak prawdziwe.

## Reguły

1. Wszystkie akcje dodajemy przed pierwszym tickiem i przed startem nagrywania lub odtwarzania.
2. Systemy ECS nie sięgają do `Input`. Gra raz na tick przepisuje akcje do komponentu-singletonu (w zabawce `PlayerInput`), a systemy czytają ten komponent. Dzięki temu wejście danego ticku jest w zrzucie stanu.
3. Zdarzenia okna przetwarzamy w `Game::BeginFrame` (`ProcessPlatformEvents`), czyli przed tickami klatki.
4. Wszystko, co ma się odtwarzać z nagrania, musi przejść przez akcje. Odczyt urządzenia z pominięciem `Input` nie trafi do nagrania.
5. Escape: domyślnie kończy `GameLoop` (`GameLoopConfig::escape_quits`, zob. [game_loop.md](game_loop.md)). Gra, która go używa (menu pauzy), ustawia `escape_quits = false` i wiąże `Key::Escape` z własną akcją, która wtedy jest nagrywana i odtwarzana jak każdy inny klawisz.

## Flagi programu

- `--record PLIK`: zapisz wejście tego przebiegu.
- `--replay PLIK`: weź wejście z nagrania zamiast z urządzeń. Bez `--ticks` przebieg trwa tyle ticków, ile ma nagranie.
- Obie naraz są dozwolone (odtwórz i nagraj ponownie).

Przykład: `build\dev\bin\toy.exe --headless --replay game\tests\recordings\walk_jump_look.txt --dump-state stan.json --dump-frame klatka.png`

## Format nagrania

Zwykły tekst, który można napisać ręcznie. `#` zaczyna komentarz.

```
poligon-input 1
ticks_per_second 60
action move_x
action jump
tick 30 move_x=1
tick 60 jump=1
tick 62 jump=0
end 480
```

- `tick N nazwa=wartość ...` podaje wartości, które zmieniły się w ticku N; wartość obowiązuje do następnej zmiany. Numery ticków muszą rosnąć.
- `first_tick N` (opcjonalnie, po `ticks_per_second`): nagranie zaczęło się od ticku N (`Input::SetFirstTick`, przebieg idący dalej od zapisu albo zrzutu); odtwarza się tylko w przebiegu zaczynającym się tam albo później. Przebieg zaczynający się od N odtwarza całe nagranie od 0 z wartościami, jakie ma w N.
- `end N` to liczba ticków nagrania; po niej wszystkie akcje wracają do 0. Plik bez `end` (ucięty przez awarię) też się wczytuje.
- Plik może deklarować podzbiór akcji gry; pozostałe mają wartość 0. Akcja, której gra nie zna, jest błędem, podobnie jak inna liczba ticków na sekundę.
- Liczby zapisujemy z 9 cyframi znaczącymi, więc `float` wraca dokładnie.
- Plik jest zapisywany na bieżąco i opróżniany po każdej zmianie, więc przetrwa awarię gry.

## Powiązania jako tekst

`Input::WriteBindings` i `ReadBindings`: plik zastępuje własne powiązania gry dla akcji, które wymienia (`ApplicationConfig::bindings`, `bindings.txt` projektu, czytany po `OnSetUpInput`); zapisuje go okno Keys edytora i `keys.bind` (`key=W`, `mouse:Left`, `gamepad:South`, `gamepad_axis:LeftX`, `joystick:3`, `joystick_axis:2`, `joystick_hat:0:Up`, z `device=`, `joystick=` i `dead_zone=`); `keys.devices` wymienia podłączone kontrolery.

```
poligon-bindings 1
action forward
key W 1
key S -1
action fire
mouse_button Left 1
action look_x
mouse_x 0.002
gamepad_axis RightX 0.05 dead_zone=0.15
action throttle
joystick_axis 2 -1 dead_zone=0 joystick=030000004f04000004b3000000000000
action trim
joystick_hat 0 Up 1
joystick_hat 0 Down -1
action jump
gamepad_button South 1 device=0
joystick_button 3 1
action ui_pointer_x
mouse_position_x 1
action ui_scroll
mouse_wheel 1
```

Słowa po wartości kontrolera to opcje: `device=GNIAZDO`, `joystick=GUID` (joysticki), `dead_zone=D` (osie). Akcja, której gra nie ma, jest pomijana; zły klawisz albo liczba to błąd z wierszem. Nagrania trzymają akcje, więc zmieniony klawisz odtwarza się jak przedtem. `HoldAction` (urządzenia ręczne) trzyma akcję bez klawisza, dla narzędzi i testów; `ReadInputDevices` to klawiatura, mysz, pady i joysticki takie, jakie są, dla gospodarza, który daje grze wejście (Play w edytorze).

## Ograniczenia

- Urządzenie, które SDL mapuje jako pad, jest czytane tylko jako pad: jego surowe osie joysticka nie są dostępne. Drążek lotniczy, dla którego SDL miałby mapowanie pada, wiązałoby się nazwami pada.
- Bez wibracji (force feedback), żyroskopu, touchpada i świateł pada; przyciski i osie pada ponad wymienione 15 i 6 (łopatki, przycisk zrzutu Switcha) nie są czytane. Najwyżej 8 osi, 32 przyciski i 4 hatki joysticka.
- Gdy okno gry nie ma fokusu, SDL pozwala wartościom kontrolera tylko wracać do spoczynku (reguła samego SDL; zmienia ją `SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS`).
- Stan klawiszy jest próbkowany raz na tick; naciśnięcie i puszczenie w obrębie jednej klatki może zostać pominięte.
- Ruch myszy jest względny (przesunięcie od poprzedniego ticku), z przechwyconym kursorem albo bez. Do rozglądania się z pierwszej osoby gra woła `Renderer::SetMouseCaptured(true)` (względny tryb myszy SDL: bez kursora, bez krawędzi okna); renderer puszcza mysz, gdy okno nie ma fokusu albo okno debugowe jej chce, i przechwytuje ją z powrotem później ([debug_tools.md](debug_tools.md)). To, co obraca widok, ma zależeć tylko od stanu gry i nagranych akcji, nigdy od tego, czy mysz jest akurat przechwycona, bo inaczej odtworzenia by się różniły. `forest_scene` przechwytuje ją przy chodzeniu ze schowanymi oknami debugowymi; zabawka, gdy trzymany jest prawy przycisk.
- Nagranie zawiera tylko wejście. Zakłada ten sam stan początkowy gry; nie ma w nim ziarna ani wersji gry.

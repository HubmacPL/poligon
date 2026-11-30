# Wejście, nagrywanie i odtwarzanie

Nagłówek: `poligon/core/input.h`. Przykład: `examples/core/input`. Wzorzec w grze: `SetUpToyInput` i `UpdatePlayerInput` w `game/src/toy_world.cpp`.

## Model

- Gra nie czyta klawiatury ani myszy. Czyta **akcje**: nazwane liczby, po jednej wartości na tick (przycisk to 0 lub 1, oś to dowolna liczba).
- **Wiązania** zamieniają urządzenia na akcje: `BindKey(akcja, klawisz, wartość)` (klawisze: litery, cyfry, strzałki, Space, Enter, Tab, Backspace, lewe Shift, Control i Alt, F1 do F12, Escape), `BindMouseButton`, `BindMouseMotion`. Dwa klawisze z +1 i -1 na tej samej akcji dają oś. Wartości wiązań się sumują, więc grę obowiązuje ewentualne ograniczenie zakresu.
- Źródło wartości wybiera się raz na przebieg: prawdziwe urządzenia (`UseLiveDevices`), stan podany ręcznie (`UseManualDevices` + `SetDeviceState`, dla testów), nagranie (`StartReplay`) albo nic (wszystko 0).
- `GameLoopConfig::input = &input` sprawia, że pętla woła `AdvanceTick` przed każdym `FixedUpdate`.
- Odczyt: `GetValue`, `IsDown` (powyżej 0,5), `WasPressed` i `WasReleased` (tylko w ticku zmiany).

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
- `end N` to liczba ticków nagrania; po niej wszystkie akcje wracają do 0. Plik bez `end` (ucięty przez awarię) też się wczytuje.
- Plik może deklarować podzbiór akcji gry; pozostałe mają wartość 0. Akcja, której gra nie zna, jest błędem, podobnie jak inna liczba ticków na sekundę.
- Liczby zapisujemy z 9 cyframi znaczącymi, więc `float` wraca dokładnie.
- Plik jest zapisywany na bieżąco i opróżniany po każdej zmianie, więc przetrwa awarię gry.

## Powiązania jako tekst

`Input::WriteBindings` i `ReadBindings`: plik zastępuje własne powiązania gry dla akcji, które wymienia (`ApplicationConfig::bindings`, `bindings.txt` projektu, czytany po `OnSetUpInput`); zapisuje go okno Keys edytora i `keys.bind`.

```
poligon-bindings 1
action forward
key W 1
key S -1
action fire
mouse_button Left 1
action look_x
mouse_x 0.002
```

Akcja, której gra nie ma, jest pomijana; zły klawisz albo liczba to błąd z wierszem. Nagrania trzymają akcje, więc zmieniony klawisz odtwarza się jak przedtem. `HoldAction` (urządzenia ręczne) trzyma akcję bez klawisza, dla narzędzi i testów; `ReadInputDevices` to klawiatura i mysz takie, jakie są, dla gospodarza, który daje grze wejście (Play w edytorze).

## Ograniczenia

- Klawiatura i mysz, bez pada.
- Stan klawiszy jest próbkowany raz na tick; naciśnięcie i puszczenie w obrębie jednej klatki może zostać pominięte.
- Ruch myszy jest względny (przesunięcie od poprzedniego ticku), z przechwyconym kursorem albo bez. Do rozglądania się z pierwszej osoby gra woła `Renderer::SetMouseCaptured(true)` (względny tryb myszy SDL: bez kursora, bez krawędzi okna); renderer puszcza mysz, gdy okno nie ma fokusu albo okno debugowe jej chce, i przechwytuje ją z powrotem później ([debug_tools.md](debug_tools.md)). To, co obraca widok, ma zależeć tylko od stanu gry i nagranych akcji, nigdy od tego, czy mysz jest akurat przechwycona, bo inaczej odtworzenia by się różniły. `forest_scene` przechwytuje ją przy chodzeniu ze schowanymi oknami debugowymi; zabawka, gdy trzymany jest prawy przycisk.
- Nagranie zawiera tylko wejście. Zakłada ten sam stan początkowy gry; nie ma w nim ziarna ani wersji gry.

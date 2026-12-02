# Input, recording and replay

Header: `poligon/core/input.h`. Examples: `examples/core/input`, `examples/core/gamepad`. Tests: `input_test`, `gamepad_test`. Pattern in a game: `SetUpToyInput` and `UpdatePlayerInput` in `game/src/toy_world.cpp`.

## Model

- The game does not read the keyboard or mouse. It reads **actions**: named numbers, one value per tick (a button is 0 or 1, an axis any number).
- **Bindings** turn devices into actions: `BindKey(action, key, value)` (keys: letters, digits, arrows, Space, Enter, Tab, Backspace, left Shift, Control and Alt, F1 to F12, Escape), `BindMouseButton`, `BindMouseMotion`, `BindMousePosition` (where the cursor is in the window, in pixels: a menu's pointer), `BindMouseWheel` (notches since the previous tick), and for controllers `BindGamepadButton`, `BindGamepadAxis`, `BindJoystickButton`, `BindJoystickAxis`, `BindJoystickHat` (below). Two keys with +1 and -1 on the same action make an axis. Binding values add up, so limiting the range is the game's job.
- The source of values is chosen once per run: real devices (`UseLiveDevices`), a state supplied by hand (`UseManualDevices` + `SetDeviceState`, for tests), a recording (`StartReplay`) or nothing (everything 0).
- `GameLoopConfig::input = &input` makes the loop call `AdvanceTick` before every `FixedUpdate`.
- Reading: `GetValue`, `IsDown` (above 0.5), `WasPressed` and `WasReleased` (only on the tick of the change).

## Gamepads and joysticks

Through SDL3's gamepad and joystick API; nothing to set up, a game only binds.

- A **gamepad** is a device SDL has a mapping for (Xbox, PlayStation, Switch and many others): buttons by place (`South` is A on an Xbox pad, the cross on a PlayStation one; `East`, `West`, `North`, `Back`, `Guide`, `Start`, `LeftStick`, `RightStick`, `LeftShoulder`, `RightShoulder`, `DpadUp` ... `DpadRight`) and axes `LeftX`, `LeftY`, `RightX`, `RightY` (-1 to 1, **y down** as the mouse's: a stick pushed forward is -1), `LeftTrigger`, `RightTrigger` (0 to 1).
- A **joystick** is any other controller: a flight stick, a throttle, rudder pedals, a wheel. Its axes (0 to 7, -1 to 1 each; a throttle or a pedal too, the game shifts it if it wants 0 to 1), buttons (0 to 31) and hats (0 to 3, the small cross on a flight stick: `Up`, `Right`, `Down`, `Left`, two at once on a diagonal) are numbered as the device reports them. SDL 3.4.18 reads them all; it tells a flight stick, a throttle and a wheel apart (`SDL_GetJoystickType`), pedals have no type of their own. `ReadInputDevices().joysticks[N]` and `poligon editor-command keys.devices` give each one's name, its model (`guid`, 32 hex digits, the same for every device of one model) and how many axes, buttons and hats it has.
- **Several devices at once**: up to 4 gamepads and 4 joysticks, each in a slot (0 to 3) in the order they are found; a slot freed by a device that went away goes to the next one. A binding takes `ControllerBindingOptions`: `device` (a slot; -1, the default, is any), `joystick_guid` (only that model, so a stick, a throttle and pedals bind by what they are, whatever their slots), `dead_zone`. With any device a button counts when it is down on one of them, and an axis takes the device pushed furthest (a second pad lying on the table takes nothing away).
- **Dead zone**: what is nearer the middle than it counts as 0 and the rest is spread over 0 to 1 again, so there is no jump at its edge. A stick's is a circle over both its axes (a diagonal is not cut into a cross), 0.15 by default; a trigger's 0.05; a joystick's axis has none by default (flight sticks are precise; a worn one gets one in the bindings).
- Devices are read with the keyboard and mouse once per tick, after `ProcessPlatformEvents`. A device plugged in or taken away while the game runs is found or let go at the next tick (its actions go to 0).
- In tests: `InputDeviceState::gamepads` and `joysticks` with manual devices, like keys. `gamepad_test` also drives SDL's own virtual devices (a gamepad and a flight stick with a hat), which SDL reads the way it reads real ones.

## Rules

1. Add all actions before the first tick and before recording or replay starts.
2. ECS systems do not touch `Input`. Once per tick the game copies actions into a singleton component (`PlayerInput` in the toy), and systems read that component. This puts the tick's input into the state dump.
3. Process window events in `Game::BeginFrame` (`ProcessPlatformEvents`), that is before the frame's ticks.
4. Everything that should replay from a recording must go through actions. Reading a device around `Input` does not reach the recording.
5. Escape: by default it ends a `GameLoop` (`GameLoopConfig::escape_quits`, see [game_loop.md](game_loop.md)). A game that uses it (a pause menu) sets `escape_quits = false` and binds `Key::Escape` to an action of its own, which is then recorded and replayed like any other key.

## Program flags

- `--record FILE`: save this run's input.
- `--replay FILE`: take input from a recording instead of devices. Without `--ticks` the run lasts as many ticks as the recording.
- Both together are allowed (replay and record again).

Example: `build\dev\bin\toy.exe --headless --replay game\tests\recordings\walk_jump_look.txt --dump-state state.json --dump-frame frame.png`

## Recording format

Plain text that can be written by hand. `#` starts a comment.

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

- `tick N name=value ...` gives the values that changed at tick N; a value holds until the next change. Tick numbers must increase.
- `first_tick N` (optional, after `ticks_per_second`): the recording began at tick N (`Input::SetFirstTick`, a run going on from a save or a dump); it replays only in a run that begins there or later. A run that begins at N replays a whole recording from 0 with the values it has at N.
- `end N` is the number of ticks in the recording; after it all actions return to 0. A file without `end` (cut short by a crash) still loads.
- A file may declare a subset of the game's actions; the others are 0. An action the game does not know is an error, and so is a different tick rate.
- Numbers are written with 9 significant digits, so a `float` comes back exactly.
- The file is written as the run goes and flushed after every change, so it survives a crash of the game.

## Bindings as text

`Input::WriteBindings` and `ReadBindings`: a file takes the place of the game's own bindings for the actions it names (`ApplicationConfig::bindings`, a project's `bindings.txt`, read after `OnSetUpInput`); the editor's Keys window and `keys.bind` write it (`key=W`, `mouse:Left`, `gamepad:South`, `gamepad_axis:LeftX`, `joystick:3`, `joystick_axis:2`, `joystick_hat:0:Up`, with `device=`, `joystick=` and `dead_zone=`); `keys.devices` lists the controllers connected.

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

Words after a controller's value are options: `device=SLOT`, `joystick=GUID` (joysticks), `dead_zone=D` (axes). An action the game does not have is passed over; a wrong key or number is an error naming the line. Recordings hold actions, so a rebound key replays as before. `HoldAction` (manual devices) holds an action without a key, for tools and tests; `ReadInputDevices` is the keyboard, mouse, gamepads and joysticks as they are, for a host that gives a game its input (the editor's Play).

## Limits

- A device SDL maps as a gamepad is read only as one: its raw joystick axes are not offered. A flight stick SDL had a gamepad mapping for would be bound by gamepad names.
- No force feedback (rumble), no gyroscope or touchpad of a pad, no lights; a gamepad's buttons and axes beyond the 15 and 6 above (paddles, a Switch's capture button) are not read. At most 8 axes, 32 buttons and 4 hats of a joystick.
- SDL lets a controller's values only go back towards rest while the game's window has no focus (SDL's own rule; `SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS` changes it).
- Key state is sampled once per tick; a press and release within one frame can be missed.
- Mouse motion is relative (the movement since the previous tick), with or without the cursor captured. For first-person look a game calls `Renderer::SetMouseCaptured(true)` (SDL's relative mouse mode: no cursor, no window edge); the renderer lets the mouse go while the window has no focus or a debug window wants it, and takes it back after ([debug_tools.md](debug_tools.md)). What turns the view must depend on the game's state and recorded actions only, never on whether the mouse is captured at the moment, or replays would differ. `forest_scene` captures it while walking with the debug windows hidden; the toy while the right button is held.
- A recording holds input only. It assumes the same starting state of the game; it stores neither a seed nor the game version.

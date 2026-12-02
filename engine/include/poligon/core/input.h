#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace poligon {

// Input for the simulation is a set of named ACTIONS, each a single number per tick
// (0 or 1 for a button, any value for an axis). The game reads actions, never devices.
// Where the numbers come from is chosen once per run:
//   - live devices: keyboard and mouse, through the bindings below;
//   - manual: the program supplies the device state itself (used by tests);
//   - replay: a recording file; devices are ignored;
//   - none of the above: every action stays 0.
// Because the simulation only ever sees the per-tick action values, replaying a recording
// gives it exactly the same input as the original run.

enum class Key {
    A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Digit0, Digit1, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9,
    Left, Right, Up, Down,
    Space, Enter, Tab, Backspace, LeftShift, LeftControl, LeftAlt,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Escape,  // by default it also ends a GameLoop (GameLoopConfig::escape_quits)
    Count
};

// The name of a key as bindings' files have it ("W", "Digit1", "LeftShift"); Key::Count for a name that is none.
const char* GetKeyName(Key key);
Key FindKey(const std::string& name);

enum class MouseButton { Left, Right, Middle, Count };

enum class MouseAxis { X, Y };

// A gamepad's buttons, by place as SDL names them: South is A on an Xbox pad and the cross on a PlayStation one.
enum class GamepadButton {
    South, East, West, North,
    Back, Guide, Start,
    LeftStick, RightStick, LeftShoulder, RightShoulder,
    DpadUp, DpadDown, DpadLeft, DpadRight,
    Count
};

// Sticks are -1 to 1 with y DOWN (as the mouse: pushed forward is -1); triggers are 0 to 1.
enum class GamepadAxis { LeftX, LeftY, RightX, RightY, LeftTrigger, RightTrigger, Count };

// A joystick's hat (the little cross on a flight stick): four directions, two may be held at once.
enum class HatDirection { Up, Right, Down, Left, Count };

const char* GetGamepadButtonName(GamepadButton button);   // "South", "DpadUp"
GamepadButton FindGamepadButton(const std::string& name);  // Count for a name that is none
const char* GetGamepadAxisName(GamepadAxis axis);          // "LeftX", "RightTrigger"
GamepadAxis FindGamepadAxis(const std::string& name);
const char* GetHatDirectionName(HatDirection direction);   // "Up"
HatDirection FindHatDirection(const std::string& name);

// How many devices are read at once, and how much of a joystick.
constexpr int kMaxGamepads = 4;
constexpr int kMaxJoysticks = 4;
constexpr int kMaxJoystickAxes = 8;
constexpr int kMaxJoystickButtons = 32;
constexpr int kMaxJoystickHats = 4;

// A device SDL knows as a gamepad (Xbox, PlayStation, Switch and the many it has a mapping for), as it is
// now, before any dead zone. Slots are given in the order devices are found; a slot freed by a device that
// went away is given to the next one.
struct GamepadState {
    bool connected = false;
    bool buttons[static_cast<int>(GamepadButton::Count)] = {};
    float axes[static_cast<int>(GamepadAxis::Count)] = {};
};

// Any other game controller (a flight stick, a throttle, rudder pedals, a wheel): numbered axes, buttons and
// hats as the device reports them. Axes are -1 to 1 (a throttle or a pedal too: the game shifts it if it wants
// 0 to 1). `guid` (32 hex digits, the same for every device of one model) and `name` say which it is.
struct JoystickState {
    bool connected = false;
    char guid[33] = {};
    char name[64] = {};
    int axis_count = 0;
    int button_count = 0;
    int hat_count = 0;
    float axes[kMaxJoystickAxes] = {};
    bool buttons[kMaxJoystickButtons] = {};
    bool hats[kMaxJoystickHats][static_cast<int>(HatDirection::Count)] = {};
};

// State of the devices at one moment. Mouse motion is the movement since the previous tick, in pixels.
struct InputDeviceState {
    bool keys[static_cast<int>(Key::Count)] = {};
    bool mouse_buttons[static_cast<int>(MouseButton::Count)] = {};
    float mouse_motion_x = 0.0f;
    float mouse_motion_y = 0.0f;
    // Where the cursor is in the window, in pixels from its top-left corner (a menu's pointer), and how far
    // the wheel turned since the previous tick (notches, away from the user is positive).
    float mouse_x = 0.0f;
    float mouse_y = 0.0f;
    float mouse_wheel = 0.0f;
    GamepadState gamepads[kMaxGamepads];
    JoystickState joysticks[kMaxJoysticks];
};

// The keyboard, the mouse, gamepads and joysticks as they are now, also while debug windows use them; mouse
// motion since the last call. For a program that gives a game its input itself (SetDeviceState).
InputDeviceState ReadInputDevices();

// Which binding of an axis or button of a controller is meant.
struct ControllerBindingOptions {
    // The slot (0 to 3) of one device; -1: any. With any, a button counts when it is down on one of them and an
    // axis takes the device that is pushed furthest, so a second pad lying on the table does not take away.
    int device = -1;
    // Of a joystick: only a device of this model (its `guid`); empty: any. Wins over `device` when both are given.
    std::string joystick_guid;
    // An axis: what is nearer the middle than this counts as 0, and the rest is spread over 0 to 1 again, so
    // there is no jump at its edge. -1: the default (0.15 for a stick, measured over both of its axes together;
    // 0.05 for a trigger; 0 for a joystick's axis).
    float dead_zone = -1.0f;
};

// Identifies an action created by Input::AddAction.
struct InputAction {
    int index = -1;
};

class Input {
public:
    Input();
    ~Input();
    Input(const Input&) = delete;
    Input& operator=(const Input&) = delete;

    // --- Setup, before the first tick -------------------------------------------------

    // Names may contain letters, digits and '_'. They identify actions in recording files.
    InputAction AddAction(const char* name);

    // While the key or button is down it adds `value` to the action. Bind two keys with
    // +1 and -1 to the same action to make an axis.
    void BindKey(InputAction action, Key key, float value = 1.0f);
    void BindMouseButton(InputAction action, MouseButton button, float value = 1.0f);
    // Adds mouse movement since the previous tick, in pixels, multiplied by `scale`.
    void BindMouseMotion(InputAction action, MouseAxis axis, float scale = 1.0f);
    // Adds where the cursor is in the window, in pixels, times `scale`: a menu's pointer, recorded and
    // replayed like any action.
    void BindMousePosition(InputAction action, MouseAxis axis, float scale = 1.0f);
    // Adds the wheel's turn since the previous tick, in notches, times `scale`.
    void BindMouseWheel(InputAction action, float scale = 1.0f);

    // Gamepads and joysticks. A button adds `value` while it is down; an axis adds its position (after the dead
    // zone) times `scale`.
    void BindGamepadButton(InputAction action, GamepadButton button, float value = 1.0f, const ControllerBindingOptions& options = {});
    void BindGamepadAxis(InputAction action, GamepadAxis axis, float scale = 1.0f, const ControllerBindingOptions& options = {});
    void BindJoystickButton(InputAction action, int button, float value = 1.0f, const ControllerBindingOptions& options = {});
    void BindJoystickAxis(InputAction action, int axis, float scale = 1.0f, const ControllerBindingOptions& options = {});
    void BindJoystickHat(InputAction action, int hat, HatDirection direction, float value = 1.0f, const ControllerBindingOptions& options = {});

    // Bindings as text:
    //
    //     poligon-bindings 1
    //     action forward
    //     key W 1
    //     key S -1
    //     action fire
    //     mouse_button Left 1
    //     action look_x
    //     mouse_x 0.002
    //     action pointer_x
    //     mouse_position_x 1
    //     action scroll
    //     mouse_wheel 1
    //     gamepad_axis RightX 0.05 dead_zone=0.15
    //     action throttle
    //     joystick_axis 2 -1 dead_zone=0 joystick=030000004f04000004b3000000000000
    //     action trim_up
    //     joystick_hat 0 Up 1
    //
    // Words after the value are options: device=N (a slot), joystick=GUID, dead_zone=D (axes).
    // Read, they take the place of the actions' named; the others keep theirs. Errors name the line; an
    // action the game does not have is passed over (a file from another version of the game).
    std::string WriteBindings() const;
    bool ReadBindings(const std::string& text, std::string& error);

    // Read the real keyboard and mouse every tick. Needs a Renderer with a window.
    void UseLiveDevices();
    // Use the state given to SetDeviceState instead of real devices.
    void UseManualDevices();
    void SetDeviceState(const InputDeviceState& state);
    // With manual devices: adds a value to an action on every tick until it is released, as if what it is
    // bound to were held (a tool or a test that knows actions, not keys).
    void HoldAction(InputAction action, float value);
    void ReleaseActions();

    // Take action values from a recording instead of devices. Fails (returns false, fills
    // `error`) if the file is malformed, was recorded at another tick rate, or names an
    // action this game does not have.
    bool StartReplay(const char* path, int ticks_per_second, std::string& error);
    // Number of ticks in the recording being replayed, 0 when not replaying.
    std::int64_t GetReplayTickCount() const;

    // Write every tick's action values to a file. Works together with any source, also replay.
    // The file is flushed as it is written, so it survives a crash of the game.
    bool StartRecording(const char* path, int ticks_per_second, std::string& error);
    // Completes the recording file. Called automatically by the destructor.
    // Returns false if the file could not be written completely.
    bool FinishRecording();

    // --- Every tick ---------------------------------------------------------------------

    // The first tick is `tick` instead of 0 (a game going on from a save; GameLoopConfig::first_tick calls
    // it). Before the first tick, and before StartRecording, which then writes "first_tick N" (a replay of
    // such a file needs the same first tick). A replay from 0 started at N takes the values it holds at N.
    void SetFirstTick(std::int64_t tick);
    // Moves the next tick to `tick` between ticks (GameLoop::SetNextTick): not while recording or replaying.
    void SetNextTick(std::int64_t tick);

    // Computes the action values for the given tick. GameLoop calls this before
    // Game::FixedUpdate when GameLoopConfig::input is set; ticks must be 0, 1, 2, ...
    // (or N, N + 1, ... after SetFirstTick).
    void AdvanceTick(std::int64_t tick_index);

    float GetValue(InputAction action) const;
    // True while the value is above 0.5.
    bool IsDown(InputAction action) const;
    // True only on the tick the action went down / up.
    bool WasPressed(InputAction action) const;
    bool WasReleased(InputAction action) const;

    int GetActionCount() const;
    const char* GetActionName(InputAction action) const;

private:
    enum class Source { None, Live, Manual, Replay };
    enum class BindingKind { Key, MouseButton, MouseMotionX, MouseMotionY, GamepadButton, GamepadAxis, JoystickButton, JoystickAxis, JoystickHat,
                             MousePositionX, MousePositionY, MouseWheel };

    struct Binding {
        int action;
        BindingKind kind;
        int code;  // Key, MouseButton, GamepadButton or GamepadAxis as a number, a joystick's axis, button or hat; unused for motion
        float value;
        int direction = 0;  // of a hat
        ControllerBindingOptions options;
    };

    void AddControllerBinding(InputAction action, BindingKind kind, int code, int direction, float value,
                              const ControllerBindingOptions& options, const char* function_name);
    float ReadControllerBinding(const Binding& binding, const InputDeviceState& state) const;

    struct ReplayEvent {
        std::int64_t tick;
        int action;
        float value;
    };

    int CheckAction(InputAction action, const char* function_name) const;
    void ComputeFromDevices(const InputDeviceState& state);
    void WriteRecordedTick(std::int64_t tick_index);

    std::vector<std::string> action_names_;
    std::vector<Binding> bindings_;
    std::vector<float> values_;
    std::vector<float> previous_values_;
    Source source_ = Source::None;
    InputDeviceState manual_state_;
    std::vector<float> held_values_;
    std::int64_t next_tick_ = 0;
    std::int64_t first_tick_ = 0;
    bool ticked_ = false;

    std::vector<ReplayEvent> replay_events_;
    size_t replay_cursor_ = 0;
    std::int64_t replay_tick_count_ = 0;

    std::FILE* recording_file_ = nullptr;
    std::vector<float> recorded_values_;
    bool recording_failed_ = false;
};

} // namespace poligon

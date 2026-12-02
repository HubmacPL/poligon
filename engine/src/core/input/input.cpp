#include "poligon/core/input.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <sstream>

#include <SDL3/SDL.h>
#include <imgui.h>

#include "mouse_wheel.h"
#include "poligon/core/fatal_error.h"

namespace poligon {

namespace {

// Recording file format, version 1 (plain text, one statement per line, '#' starts a comment):
//   poligon-input 1
//   ticks_per_second 60
//   action <name>              one line per action
//   tick <n> <name>=<value>... values that changed at tick n; a value stays until changed again
//   end <tick count>           total number of ticks in the recording
constexpr const char* kFormatName = "poligon-input";
constexpr int kFormatVersion = 1;

const SDL_Scancode kKeyToScancode[static_cast<int>(Key::Count)] = {
    SDL_SCANCODE_A,     SDL_SCANCODE_B,     SDL_SCANCODE_C,         SDL_SCANCODE_D,      SDL_SCANCODE_E,
    SDL_SCANCODE_F,     SDL_SCANCODE_G,     SDL_SCANCODE_H,         SDL_SCANCODE_I,      SDL_SCANCODE_J,
    SDL_SCANCODE_K,     SDL_SCANCODE_L,     SDL_SCANCODE_M,         SDL_SCANCODE_N,      SDL_SCANCODE_O,
    SDL_SCANCODE_P,     SDL_SCANCODE_Q,     SDL_SCANCODE_R,         SDL_SCANCODE_S,      SDL_SCANCODE_T,
    SDL_SCANCODE_U,     SDL_SCANCODE_V,     SDL_SCANCODE_W,         SDL_SCANCODE_X,      SDL_SCANCODE_Y,
    SDL_SCANCODE_Z,     SDL_SCANCODE_0,     SDL_SCANCODE_1,         SDL_SCANCODE_2,      SDL_SCANCODE_3,
    SDL_SCANCODE_4,     SDL_SCANCODE_5,     SDL_SCANCODE_6,         SDL_SCANCODE_7,      SDL_SCANCODE_8,
    SDL_SCANCODE_9,     SDL_SCANCODE_LEFT,  SDL_SCANCODE_RIGHT,     SDL_SCANCODE_UP,     SDL_SCANCODE_DOWN,
    SDL_SCANCODE_SPACE, SDL_SCANCODE_RETURN, SDL_SCANCODE_TAB,      SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_LSHIFT,
    SDL_SCANCODE_LCTRL, SDL_SCANCODE_LALT,
    SDL_SCANCODE_F1,    SDL_SCANCODE_F2,    SDL_SCANCODE_F3,        SDL_SCANCODE_F4,     SDL_SCANCODE_F5,
    SDL_SCANCODE_F6,    SDL_SCANCODE_F7,    SDL_SCANCODE_F8,        SDL_SCANCODE_F9,     SDL_SCANCODE_F10,
    SDL_SCANCODE_F11,   SDL_SCANCODE_F12,   SDL_SCANCODE_ESCAPE,
};

// Gamepads and joysticks that are open, by slot. SDL gives every connection an id of its own (never reused
// while SDL runs); 0 is none.
struct OpenControllers {
    SDL_JoystickID gamepad_ids[kMaxGamepads] = {};
    SDL_Gamepad* gamepads[kMaxGamepads] = {};
    SDL_JoystickID joystick_ids[kMaxJoysticks] = {};
    SDL_Joystick* joysticks[kMaxJoysticks] = {};
};

OpenControllers& GetOpenControllers() {
    static OpenControllers controllers;
    return controllers;
}

float NormalizeAxis(Sint16 value) {
    return std::clamp(static_cast<float>(value) / static_cast<float>(SDL_JOYSTICK_AXIS_MAX), -1.0f, 1.0f);
}

// Opens what has come since the last call and closes what has gone, then reads all of it. SDL brings the
// devices' state up to date when the window's events are read (ProcessPlatformEvents).
void ReadControllers(InputDeviceState& state) {
    OpenControllers& open = GetOpenControllers();
    if (!SDL_WasInit(SDL_INIT_GAMEPAD)) {
        open = OpenControllers{};  // SDL was ended and started again: what was open is gone with it
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
            return;
        }
    }
    int count = 0;
    SDL_JoystickID* ids = SDL_GetJoysticks(&count);
    const auto present = [&](SDL_JoystickID id) {
        for (int i = 0; i < count; ++i) {
            if (ids[i] == id) {
                return true;
            }
        }
        return false;
    };
    for (int slot = 0; slot < kMaxGamepads; ++slot) {
        if (open.gamepad_ids[slot] != 0 && !present(open.gamepad_ids[slot])) {
            SDL_CloseGamepad(open.gamepads[slot]);
            open.gamepad_ids[slot] = 0;
            open.gamepads[slot] = nullptr;
        }
    }
    for (int slot = 0; slot < kMaxJoysticks; ++slot) {
        if (open.joystick_ids[slot] != 0 && !present(open.joystick_ids[slot])) {
            SDL_CloseJoystick(open.joysticks[slot]);
            open.joystick_ids[slot] = 0;
            open.joysticks[slot] = nullptr;
        }
    }
    for (int i = 0; i < count; ++i) {
        const SDL_JoystickID id = ids[i];
        const bool gamepad = SDL_IsGamepad(id);
        SDL_JoystickID* slot_ids = gamepad ? open.gamepad_ids : open.joystick_ids;
        const int slots = gamepad ? kMaxGamepads : kMaxJoysticks;
        int free_slot = -1;
        bool known = false;
        for (int slot = 0; slot < slots; ++slot) {
            known = known || slot_ids[slot] == id;
            if (slot_ids[slot] == 0 && free_slot < 0) {
                free_slot = slot;
            }
        }
        if (known || free_slot < 0) {
            continue;
        }
        if (gamepad) {
            open.gamepads[free_slot] = SDL_OpenGamepad(id);
            open.gamepad_ids[free_slot] = open.gamepads[free_slot] != nullptr ? id : 0;
        } else {
            open.joysticks[free_slot] = SDL_OpenJoystick(id);
            open.joystick_ids[free_slot] = open.joysticks[free_slot] != nullptr ? id : 0;
        }
    }
    SDL_free(ids);

    for (int slot = 0; slot < kMaxGamepads; ++slot) {
        SDL_Gamepad* gamepad = open.gamepads[slot];
        if (gamepad == nullptr) {
            continue;
        }
        GamepadState& pad = state.gamepads[slot];
        pad.connected = true;
        for (int button = 0; button < static_cast<int>(GamepadButton::Count); ++button) {
            pad.buttons[button] = SDL_GetGamepadButton(gamepad, static_cast<SDL_GamepadButton>(SDL_GAMEPAD_BUTTON_SOUTH + button));
        }
        for (int axis = 0; axis < static_cast<int>(GamepadAxis::Count); ++axis) {
            pad.axes[axis] = NormalizeAxis(SDL_GetGamepadAxis(gamepad, static_cast<SDL_GamepadAxis>(SDL_GAMEPAD_AXIS_LEFTX + axis)));
        }
    }
    for (int slot = 0; slot < kMaxJoysticks; ++slot) {
        SDL_Joystick* joystick = open.joysticks[slot];
        if (joystick == nullptr) {
            continue;
        }
        JoystickState& stick = state.joysticks[slot];
        stick.connected = true;
        SDL_GUIDToString(SDL_GetJoystickGUID(joystick), stick.guid, static_cast<int>(sizeof(stick.guid)));
        const char* name = SDL_GetJoystickName(joystick);
        std::snprintf(stick.name, sizeof(stick.name), "%s", name != nullptr ? name : "");
        stick.axis_count = std::min(std::max(SDL_GetNumJoystickAxes(joystick), 0), kMaxJoystickAxes);
        stick.button_count = std::min(std::max(SDL_GetNumJoystickButtons(joystick), 0), kMaxJoystickButtons);
        stick.hat_count = std::min(std::max(SDL_GetNumJoystickHats(joystick), 0), kMaxJoystickHats);
        for (int axis = 0; axis < stick.axis_count; ++axis) {
            stick.axes[axis] = NormalizeAxis(SDL_GetJoystickAxis(joystick, axis));
        }
        for (int button = 0; button < stick.button_count; ++button) {
            stick.buttons[button] = SDL_GetJoystickButton(joystick, button);
        }
        for (int hat = 0; hat < stick.hat_count; ++hat) {
            const Uint8 value = SDL_GetJoystickHat(joystick, hat);
            // SDL_HAT_UP, RIGHT, DOWN and LEFT are the bits 1, 2, 4 and 8, in HatDirection's order.
            for (int direction = 0; direction < static_cast<int>(HatDirection::Count); ++direction) {
                stick.hats[hat][direction] = (value & (1u << direction)) != 0;
            }
        }
    }
}

// The wheel's turn: SDL gives it only as events, which ProcessPlatformEvents reads (AddMouseWheel).
float g_mouse_wheel = 0.0f;

void ReadRawDeviceState(InputDeviceState& state) {
    state = InputDeviceState{};
    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        return;
    }

    int key_count = 0;
    const bool* keys = SDL_GetKeyboardState(&key_count);
    for (int key = 0; key < static_cast<int>(Key::Count); ++key) {
        const int scancode = static_cast<int>(kKeyToScancode[key]);
        state.keys[key] = scancode < key_count && keys[scancode];
    }

    // Relative state is the movement accumulated since the previous call, which is once per tick.
    const SDL_MouseButtonFlags buttons = SDL_GetRelativeMouseState(&state.mouse_motion_x, &state.mouse_motion_y);
    state.mouse_buttons[static_cast<int>(MouseButton::Left)] = (buttons & SDL_BUTTON_LMASK) != 0;
    state.mouse_buttons[static_cast<int>(MouseButton::Right)] = (buttons & SDL_BUTTON_RMASK) != 0;
    state.mouse_buttons[static_cast<int>(MouseButton::Middle)] = (buttons & SDL_BUTTON_MMASK) != 0;

    float x = 0.0f;
    float y = 0.0f;
    SDL_GetMouseState(&x, &y);
    state.mouse_x = x;
    state.mouse_y = y;
    state.mouse_wheel = TakeMouseWheel();

    ReadControllers(state);
}

void ReadLiveDeviceState(InputDeviceState& state) {
    ReadRawDeviceState(state);
    // While a debug window (poligon/debug/debug_ui.h) is using the mouse or the keyboard, the
    // game sees them as untouched: dragging a slider must not also turn the camera.
    if (ImGui::GetCurrentContext() != nullptr) {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.WantCaptureMouse) {
            state.mouse_motion_x = 0.0f;
            state.mouse_motion_y = 0.0f;
            state.mouse_wheel = 0.0f;
            for (bool& button : state.mouse_buttons) {
                button = false;
            }
        }
        if (io.WantCaptureKeyboard) {
            for (bool& key : state.keys) {
                key = false;
            }
        }
    }
}

bool IsValidActionName(const char* name) {
    if (name == nullptr || name[0] == '\0') {
        return false;
    }
    for (const char* c = name; *c != '\0'; ++c) {
        const bool letter = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z');
        const bool digit = *c >= '0' && *c <= '9';
        if (!letter && !digit && *c != '_') {
            return false;
        }
    }
    return true;
}

// 9 significant digits are enough to read a float back exactly.
std::string FormatFloat(float value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.9g", static_cast<double>(value));
    return buffer;
}

template <typename T>
bool ParseNumber(const std::string& text, T& value) {
    const char* begin = text.data();
    const char* end = begin + text.size();
    const std::from_chars_result parsed = std::from_chars(begin, end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end && !text.empty();
}

std::vector<std::string> SplitWords(const std::string& line) {
    std::vector<std::string> words;
    std::istringstream stream(line);
    std::string word;
    while (stream >> word) {
        words.push_back(word);
    }
    return words;
}

} // namespace

void AddMouseWheel(float notches) {
    g_mouse_wheel += notches;
}

float TakeMouseWheel() {
    const float notches = g_mouse_wheel;
    g_mouse_wheel = 0.0f;
    return notches;
}

Input::Input() = default;

Input::~Input() {
    FinishRecording();
}

InputAction Input::AddAction(const char* name) {
    if (ticked_ || recording_file_ != nullptr || source_ == Source::Replay) {
        FatalError("Input::AddAction: add all actions before recording, replay and the first tick");
    }
    if (!IsValidActionName(name)) {
        FatalError("Input::AddAction: a name may contain only letters, digits and '_'");
    }
    for (const std::string& existing : action_names_) {
        if (existing == name) {
            FatalError("Input::AddAction: an action with this name already exists");
        }
    }
    action_names_.emplace_back(name);
    values_.push_back(0.0f);
    previous_values_.push_back(0.0f);

    InputAction action;
    action.index = static_cast<int>(action_names_.size()) - 1;
    return action;
}

int Input::CheckAction(InputAction action, const char* function_name) const {
    if (action.index < 0 || action.index >= static_cast<int>(action_names_.size())) {
        const std::string message = std::string(function_name) + ": invalid action";
        FatalError(message.c_str());
    }
    return action.index;
}

void Input::BindKey(InputAction action, Key key, float value) {
    const int index = CheckAction(action, "Input::BindKey");
    if (key == Key::Count) {
        FatalError("Input::BindKey: invalid key");
    }
    bindings_.push_back(Binding{index, BindingKind::Key, static_cast<int>(key), value});
}

void Input::BindMouseButton(InputAction action, MouseButton button, float value) {
    const int index = CheckAction(action, "Input::BindMouseButton");
    if (button == MouseButton::Count) {
        FatalError("Input::BindMouseButton: invalid button");
    }
    bindings_.push_back(Binding{index, BindingKind::MouseButton, static_cast<int>(button), value});
}

void Input::BindMousePosition(InputAction action, MouseAxis axis, float scale) {
    const int index = CheckAction(action, "Input::BindMousePosition");
    bindings_.push_back(Binding{index, axis == MouseAxis::X ? BindingKind::MousePositionX : BindingKind::MousePositionY, 0, scale});
}

void Input::BindMouseWheel(InputAction action, float scale) {
    const int index = CheckAction(action, "Input::BindMouseWheel");
    bindings_.push_back(Binding{index, BindingKind::MouseWheel, 0, scale});
}

void Input::BindMouseMotion(InputAction action, MouseAxis axis, float scale) {
    const int index = CheckAction(action, "Input::BindMouseMotion");
    const BindingKind kind = axis == MouseAxis::X ? BindingKind::MouseMotionX : BindingKind::MouseMotionY;
    bindings_.push_back(Binding{index, kind, 0, scale});
}

void Input::AddControllerBinding(InputAction action, BindingKind kind, int code, int direction, float value,
                                 const ControllerBindingOptions& options, const char* function_name) {
    const int index = CheckAction(action, function_name);
    const int device_count = kind == BindingKind::GamepadButton || kind == BindingKind::GamepadAxis ? kMaxGamepads : kMaxJoysticks;
    if (options.device < -1 || options.device >= device_count) {
        FatalError((std::string(function_name) + ": device must be -1 (any) or a slot from 0 to " + std::to_string(device_count - 1)).c_str());
    }
    if (!(options.dead_zone < 1.0f) || (options.dead_zone < 0.0f && options.dead_zone != -1.0f)) {
        FatalError((std::string(function_name) + ": dead_zone must be from 0 to below 1, or -1 for the default").c_str());
    }
    Binding binding{index, kind, code, value};
    binding.direction = direction;
    binding.options = options;
    bindings_.push_back(binding);
}

void Input::BindGamepadButton(InputAction action, GamepadButton button, float value, const ControllerBindingOptions& options) {
    if (button >= GamepadButton::Count) {
        FatalError("Input::BindGamepadButton: invalid button");
    }
    AddControllerBinding(action, BindingKind::GamepadButton, static_cast<int>(button), 0, value, options, "Input::BindGamepadButton");
}

void Input::BindGamepadAxis(InputAction action, GamepadAxis axis, float scale, const ControllerBindingOptions& options) {
    if (axis >= GamepadAxis::Count) {
        FatalError("Input::BindGamepadAxis: invalid axis");
    }
    AddControllerBinding(action, BindingKind::GamepadAxis, static_cast<int>(axis), 0, scale, options, "Input::BindGamepadAxis");
}

void Input::BindJoystickButton(InputAction action, int button, float value, const ControllerBindingOptions& options) {
    if (button < 0 || button >= kMaxJoystickButtons) {
        FatalError("Input::BindJoystickButton: a button is from 0 to 31");
    }
    AddControllerBinding(action, BindingKind::JoystickButton, button, 0, value, options, "Input::BindJoystickButton");
}

void Input::BindJoystickAxis(InputAction action, int axis, float scale, const ControllerBindingOptions& options) {
    if (axis < 0 || axis >= kMaxJoystickAxes) {
        FatalError("Input::BindJoystickAxis: an axis is from 0 to 7");
    }
    AddControllerBinding(action, BindingKind::JoystickAxis, axis, 0, scale, options, "Input::BindJoystickAxis");
}

void Input::BindJoystickHat(InputAction action, int hat, HatDirection direction, float value, const ControllerBindingOptions& options) {
    if (hat < 0 || hat >= kMaxJoystickHats || direction >= HatDirection::Count) {
        FatalError("Input::BindJoystickHat: a hat is from 0 to 3, with a direction");
    }
    AddControllerBinding(action, BindingKind::JoystickHat, hat, static_cast<int>(direction), value, options, "Input::BindJoystickHat");
}

namespace {

constexpr float kDefaultStickDeadZone = 0.15f;
constexpr float kDefaultTriggerDeadZone = 0.05f;

bool IsStick(int axis) {
    return axis <= static_cast<int>(GamepadAxis::RightY);
}

// What is nearer the middle than `dead_zone` is 0; the rest is spread over 0 to 1 again.
float ApplyDeadZone(float value, float dead_zone) {
    const float size = std::abs(value);
    if (size <= dead_zone) {
        return 0.0f;
    }
    return std::copysign(std::min((size - dead_zone) / (1.0f - dead_zone), 1.0f), value);
}

} // namespace

float Input::ReadControllerBinding(const Binding& binding, const InputDeviceState& state) const {
    const bool gamepad = binding.kind == BindingKind::GamepadButton || binding.kind == BindingKind::GamepadAxis;
    const bool axis = binding.kind == BindingKind::GamepadAxis || binding.kind == BindingKind::JoystickAxis;
    const int slots = gamepad ? kMaxGamepads : kMaxJoysticks;
    float dead_zone = binding.options.dead_zone;
    if (dead_zone < 0.0f) {
        dead_zone = binding.kind == BindingKind::GamepadAxis ? (IsStick(binding.code) ? kDefaultStickDeadZone : kDefaultTriggerDeadZone) : 0.0f;
    }
    float best = 0.0f;
    for (int slot = 0; slot < slots; ++slot) {
        if (binding.options.joystick_guid.empty() && binding.options.device >= 0 && slot != binding.options.device) {
            continue;
        }
        float value = 0.0f;
        if (gamepad) {
            const GamepadState& pad = state.gamepads[slot];
            if (!pad.connected) {
                continue;
            }
            if (!axis) {
                value = pad.buttons[binding.code] ? 1.0f : 0.0f;
            } else if (IsStick(binding.code)) {
                // A stick's dead zone is a circle over both of its axes, so a diagonal is not cut into a cross.
                const int first = binding.code & ~1;
                const float x = pad.axes[first];
                const float y = pad.axes[first + 1];
                const float length = std::sqrt(x * x + y * y);
                const float kept = ApplyDeadZone(length, dead_zone);
                value = length > 0.0f ? pad.axes[binding.code] * kept / length : 0.0f;
            } else {
                value = ApplyDeadZone(pad.axes[binding.code], dead_zone);
            }
        } else {
            const JoystickState& stick = state.joysticks[slot];
            if (!stick.connected || (!binding.options.joystick_guid.empty() && binding.options.joystick_guid != stick.guid)) {
                continue;
            }
            switch (binding.kind) {
            case BindingKind::JoystickButton:
                value = binding.code < stick.button_count && stick.buttons[binding.code] ? 1.0f : 0.0f;
                break;
            case BindingKind::JoystickAxis:
                value = binding.code < stick.axis_count ? ApplyDeadZone(stick.axes[binding.code], dead_zone) : 0.0f;
                break;
            default:
                value = binding.code < stick.hat_count && stick.hats[binding.code][binding.direction] ? 1.0f : 0.0f;
                break;
            }
        }
        if (std::abs(value) > std::abs(best)) {
            best = value;
        }
    }
    return best * binding.value;
}

namespace {

const char* const kKeyNames[static_cast<int>(Key::Count)] = {
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
    "Digit0", "Digit1", "Digit2", "Digit3", "Digit4", "Digit5", "Digit6", "Digit7", "Digit8", "Digit9",
    "Left", "Right", "Up", "Down",
    "Space", "Enter", "Tab", "Backspace", "LeftShift", "LeftControl", "LeftAlt",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
    "Escape",
};
const char* const kMouseButtonNames[] = {"Left", "Right", "Middle"};
const char* const kGamepadButtonNames[static_cast<int>(GamepadButton::Count)] = {
    "South", "East", "West", "North", "Back", "Guide", "Start", "LeftStick", "RightStick",
    "LeftShoulder", "RightShoulder", "DpadUp", "DpadDown", "DpadLeft", "DpadRight",
};
const char* const kGamepadAxisNames[static_cast<int>(GamepadAxis::Count)] = {
    "LeftX", "LeftY", "RightX", "RightY", "LeftTrigger", "RightTrigger",
};
const char* const kHatDirectionNames[static_cast<int>(HatDirection::Count)] = {"Up", "Right", "Down", "Left"};

template <typename T, int N>
T FindName(const char* const (&names)[N], const std::string& name) {
    for (int i = 0; i < N; ++i) {
        if (name == names[i]) {
            return static_cast<T>(i);
        }
    }
    return static_cast<T>(N);
}

std::string JoinNames(const char* const* names, int count) {
    std::string text;
    for (int i = 0; i < count; ++i) {
        text += (i > 0 ? ", " : "") + std::string(names[i]);
    }
    return text;
}

} // namespace

const char* GetGamepadButtonName(GamepadButton button) {
    return button < GamepadButton::Count ? kGamepadButtonNames[static_cast<int>(button)] : "";
}

GamepadButton FindGamepadButton(const std::string& name) {
    return FindName<GamepadButton>(kGamepadButtonNames, name);
}

const char* GetGamepadAxisName(GamepadAxis axis) {
    return axis < GamepadAxis::Count ? kGamepadAxisNames[static_cast<int>(axis)] : "";
}

GamepadAxis FindGamepadAxis(const std::string& name) {
    return FindName<GamepadAxis>(kGamepadAxisNames, name);
}

const char* GetHatDirectionName(HatDirection direction) {
    return direction < HatDirection::Count ? kHatDirectionNames[static_cast<int>(direction)] : "";
}

HatDirection FindHatDirection(const std::string& name) {
    return FindName<HatDirection>(kHatDirectionNames, name);
}

const char* GetKeyName(Key key) {
    return key < Key::Count ? kKeyNames[static_cast<int>(key)] : "";
}

Key FindKey(const std::string& name) {
    for (int i = 0; i < static_cast<int>(Key::Count); ++i) {
        if (name == kKeyNames[i]) {
            return static_cast<Key>(i);
        }
    }
    return Key::Count;
}

std::string Input::WriteBindings() const {
    std::string text = "poligon-bindings 1\n";
    for (size_t action = 0; action < action_names_.size(); ++action) {
        text += "action " + action_names_[action] + "\n";
        for (const Binding& binding : bindings_) {
            if (binding.action != static_cast<int>(action)) {
                continue;
            }
            switch (binding.kind) {
            case BindingKind::Key:
                text += std::string("key ") + kKeyNames[binding.code] + " ";
                break;
            case BindingKind::MouseButton:
                text += std::string("mouse_button ") + kMouseButtonNames[binding.code] + " ";
                break;
            case BindingKind::MouseMotionX:
                text += "mouse_x ";
                break;
            case BindingKind::MouseMotionY:
                text += "mouse_y ";
                break;
            case BindingKind::MousePositionX:
                text += "mouse_position_x ";
                break;
            case BindingKind::MousePositionY:
                text += "mouse_position_y ";
                break;
            case BindingKind::MouseWheel:
                text += "mouse_wheel ";
                break;
            case BindingKind::GamepadButton:
                text += std::string("gamepad_button ") + kGamepadButtonNames[binding.code] + " ";
                break;
            case BindingKind::GamepadAxis:
                text += std::string("gamepad_axis ") + kGamepadAxisNames[binding.code] + " ";
                break;
            case BindingKind::JoystickButton:
                text += "joystick_button " + std::to_string(binding.code) + " ";
                break;
            case BindingKind::JoystickAxis:
                text += "joystick_axis " + std::to_string(binding.code) + " ";
                break;
            case BindingKind::JoystickHat:
                text += "joystick_hat " + std::to_string(binding.code) + " " + kHatDirectionNames[binding.direction] + " ";
                break;
            }
            text += FormatFloat(binding.value);
            if (binding.kind >= BindingKind::GamepadButton && binding.kind <= BindingKind::JoystickHat) {
                if (binding.options.device >= 0) {
                    text += " device=" + std::to_string(binding.options.device);
                }
                if (!binding.options.joystick_guid.empty()) {
                    text += " joystick=" + binding.options.joystick_guid;
                }
                if ((binding.kind == BindingKind::GamepadAxis || binding.kind == BindingKind::JoystickAxis) && binding.options.dead_zone >= 0.0f) {
                    text += " dead_zone=" + FormatFloat(binding.options.dead_zone);
                }
            }
            text += "\n";
        }
    }
    return text;
}

bool Input::ReadBindings(const std::string& text, std::string& error) {
    std::vector<Binding> read;
    std::vector<char> named(action_names_.size(), 0);
    std::istringstream stream(text);
    int number = 0;
    bool started = false;
    int action = -2;  // -1: one the game does not have
    const auto fail = [&](const std::string& reason) {
        error = "line " + std::to_string(number) + ": " + reason;
        return false;
    };
    for (std::string line; std::getline(stream, line);) {
        ++number;
        const std::vector<std::string> words = SplitWords(line.substr(0, line.find('#')));
        if (words.empty() || words[0] == "\r") {
            continue;
        }
        if (!started) {
            if (words.size() < 2 || words[0] != "poligon-bindings" || words[1] != "1") {
                return fail("the file must start with \"poligon-bindings 1\"");
            }
            started = true;
            continue;
        }
        if (words[0] == "action") {
            if (words.size() != 2) {
                return fail("action takes a name");
            }
            action = -1;
            for (size_t i = 0; i < action_names_.size(); ++i) {
                if (action_names_[i] == words[1]) {
                    action = static_cast<int>(i);
                    named[i] = 1;
                }
            }
            continue;
        }
        if (action == -2) {
            return fail("\"" + words[0] + "\" before an action");
        }
        const std::string& word = words[0];
        const bool motion = word == "mouse_x" || word == "mouse_y" || word == "mouse_position_x" || word == "mouse_position_y" || word == "mouse_wheel";
        const bool controller = word.compare(0, 8, "gamepad_") == 0 || word.compare(0, 9, "joystick_") == 0;
        const size_t positional = motion ? 2u : word == "joystick_hat" ? 4u : 3u;
        Binding binding{action, BindingKind::Key, 0, 1.0f};
        if (words.size() < positional || (!controller && words.size() != positional) || !ParseNumber(words[positional - 1], binding.value)) {
            return fail(motion ? word + " takes a number"
                        : word == "joystick_hat" ? word + " takes a hat, a direction and a number"
                                                 : word + " takes a name and a number");
        }
        int number_code = -1;
        const bool numbered = word == "joystick_button" || word == "joystick_axis" || word == "joystick_hat";
        if (numbered && (!ParseNumber(words[1], number_code) || number_code < 0 ||
                         number_code >= (word == "joystick_button" ? kMaxJoystickButtons : word == "joystick_axis" ? kMaxJoystickAxes : kMaxJoystickHats))) {
            return fail("no " + word.substr(9) + " \"" + words[1] + "\" of a joystick (axes 0 to 7, buttons 0 to 31, hats 0 to 3)");
        }
        if (word == "key") {
            const Key key = FindKey(words[1]);
            if (key == Key::Count) {
                return fail("no key \"" + words[1] + "\"");
            }
            binding.code = static_cast<int>(key);
        } else if (word == "mouse_button") {
            binding.kind = BindingKind::MouseButton;
            binding.code = words[1] == "Left" ? 0 : words[1] == "Right" ? 1 : words[1] == "Middle" ? 2 : -1;
            if (binding.code < 0) {
                return fail("no mouse button \"" + words[1] + "\" (Left, Right, Middle)");
            }
        } else if (motion) {
            binding.kind = word == "mouse_x"            ? BindingKind::MouseMotionX
                           : word == "mouse_y"          ? BindingKind::MouseMotionY
                           : word == "mouse_position_x" ? BindingKind::MousePositionX
                           : word == "mouse_position_y" ? BindingKind::MousePositionY
                                                        : BindingKind::MouseWheel;
        } else if (word == "gamepad_button") {
            binding.kind = BindingKind::GamepadButton;
            binding.code = static_cast<int>(FindGamepadButton(words[1]));
            if (binding.code == static_cast<int>(GamepadButton::Count)) {
                return fail("no gamepad button \"" + words[1] + "\" (" + JoinNames(kGamepadButtonNames, static_cast<int>(GamepadButton::Count)) + ")");
            }
        } else if (word == "gamepad_axis") {
            binding.kind = BindingKind::GamepadAxis;
            binding.code = static_cast<int>(FindGamepadAxis(words[1]));
            if (binding.code == static_cast<int>(GamepadAxis::Count)) {
                return fail("no gamepad axis \"" + words[1] + "\" (" + JoinNames(kGamepadAxisNames, static_cast<int>(GamepadAxis::Count)) + ")");
            }
        } else if (word == "joystick_button" || word == "joystick_axis") {
            binding.kind = word == "joystick_button" ? BindingKind::JoystickButton : BindingKind::JoystickAxis;
            binding.code = number_code;
        } else if (word == "joystick_hat") {
            binding.kind = BindingKind::JoystickHat;
            binding.code = number_code;
            binding.direction = static_cast<int>(FindHatDirection(words[2]));
            if (binding.direction == static_cast<int>(HatDirection::Count)) {
                return fail("no hat direction \"" + words[2] + "\" (Up, Right, Down, Left)");
            }
        } else {
            return fail("unknown word \"" + word + "\" (action, key, mouse_button, mouse_x, mouse_y, mouse_position_x, mouse_position_y, "
                        "mouse_wheel, gamepad_button, gamepad_axis, joystick_button, joystick_axis, joystick_hat)");
        }
        const bool gamepad = word.compare(0, 8, "gamepad_") == 0;
        const bool is_axis = word == "gamepad_axis" || word == "joystick_axis";
        for (size_t i = positional; i < words.size(); ++i) {
            const size_t equals = words[i].find('=');
            const std::string name = words[i].substr(0, equals);
            const std::string value = equals == std::string::npos ? std::string() : words[i].substr(equals + 1);
            if (name == "device" && ParseNumber(value, binding.options.device) && binding.options.device >= 0 &&
                binding.options.device < (gamepad ? kMaxGamepads : kMaxJoysticks)) {
                continue;
            }
            if (name == "joystick" && !gamepad && value.size() == 32 && value.find_first_not_of("0123456789abcdef") == std::string::npos) {
                binding.options.joystick_guid = value;
                continue;
            }
            if (name == "dead_zone" && is_axis && ParseNumber(value, binding.options.dead_zone) && binding.options.dead_zone >= 0.0f &&
                binding.options.dead_zone < 1.0f) {
                continue;
            }
            return fail("\"" + words[i] + "\" is no option of " + word + " (device=SLOT from 0 to 3" + (gamepad ? "" : ", joystick=GUID of 32 hex digits") +
                        (is_axis ? ", dead_zone=D from 0 to below 1" : "") + ")");
        }
        if (action >= 0) {
            read.push_back(binding);
        }
    }
    if (!started) {
        error = "the file must start with \"poligon-bindings 1\"";
        return false;
    }
    std::vector<Binding> kept;
    for (const Binding& binding : bindings_) {
        if (named[static_cast<size_t>(binding.action)] == 0) {
            kept.push_back(binding);
        }
    }
    kept.insert(kept.end(), read.begin(), read.end());
    bindings_ = std::move(kept);
    return true;
}

InputDeviceState ReadInputDevices() {
    InputDeviceState state;
    ReadRawDeviceState(state);
    return state;
}

void Input::HoldAction(InputAction action, float value) {
    const int index = CheckAction(action, "HoldAction");
    held_values_.resize(action_names_.size(), 0.0f);
    held_values_[static_cast<size_t>(index)] = value;
}

void Input::ReleaseActions() {
    held_values_.clear();
}

void Input::UseLiveDevices() {
    source_ = Source::Live;
}

void Input::UseManualDevices() {
    source_ = Source::Manual;
}

void Input::SetDeviceState(const InputDeviceState& state) {
    manual_state_ = state;
}

bool Input::StartReplay(const char* path, int ticks_per_second, std::string& error) {
    if (ticked_) {
        FatalError("Input::StartReplay: start the replay before the first tick");
    }

    std::FILE* file = nullptr;
    if (fopen_s(&file, path, "rb") != 0 || file == nullptr) {
        error = std::string("cannot open ") + path;
        return false;
    }
    std::string content;
    char buffer[4096];
    size_t read_count = 0;
    while ((read_count = std::fread(buffer, 1, sizeof(buffer), file)) > 0) {
        content.append(buffer, read_count);
    }
    std::fclose(file);

    std::vector<ReplayEvent> events;
    std::vector<std::string> file_actions;
    std::int64_t tick_count = -1;
    std::int64_t last_tick = -1;
    bool has_header = false;
    bool has_tick_rate = false;

    std::istringstream stream(content);
    std::string line;
    int line_number = 0;
    const auto fail = [&](const std::string& message) {
        error = std::string(path) + ":" + std::to_string(line_number) + ": " + message;
        return false;
    };

    while (std::getline(stream, line)) {
        ++line_number;
        const size_t comment = line.find('#');
        if (comment != std::string::npos) {
            line.erase(comment);
        }
        const std::vector<std::string> words = SplitWords(line);
        if (words.empty()) {
            continue;
        }

        if (!has_header) {
            int version = 0;
            if (words.size() != 2 || words[0] != kFormatName || !ParseNumber(words[1], version) ||
                version != kFormatVersion) {
                return fail("expected the first line to be \"poligon-input 1\"");
            }
            has_header = true;
            continue;
        }
        if (tick_count >= 0) {
            return fail("nothing may follow the \"end\" line");
        }

        if (words[0] == "ticks_per_second") {
            int file_rate = 0;
            if (words.size() != 2 || !ParseNumber(words[1], file_rate)) {
                return fail("expected \"ticks_per_second <number>\"");
            }
            if (file_rate != ticks_per_second) {
                return fail("recorded at " + std::to_string(file_rate) + " ticks per second, but the game runs at " +
                            std::to_string(ticks_per_second));
            }
            has_tick_rate = true;
        } else if (words[0] == "first_tick") {
            std::int64_t file_first = 0;
            if (words.size() != 2 || !ParseNumber(words[1], file_first) || file_first < 0) {
                return fail("expected \"first_tick <number>\"");
            }
            if (file_first > first_tick_) {
                return fail("recorded from tick " + words[1] + ", but the game starts at tick " + std::to_string(first_tick_) +
                            " (GameLoopConfig::first_tick, --first-tick)");
            }
        } else if (words[0] == "action") {
            if (words.size() != 2) {
                return fail("expected \"action <name>\"");
            }
            bool known = false;
            for (const std::string& name : action_names_) {
                known = known || name == words[1];
            }
            if (!known) {
                return fail("the game has no action named \"" + words[1] + "\"");
            }
            file_actions.push_back(words[1]);
        } else if (words[0] == "tick") {
            std::int64_t tick = 0;
            if (words.size() < 3 || !ParseNumber(words[1], tick) || tick < 0) {
                return fail("expected \"tick <number> <action>=<value> ...\"");
            }
            if (tick <= last_tick) {
                return fail("tick numbers must increase");
            }
            last_tick = tick;
            for (size_t i = 2; i < words.size(); ++i) {
                const size_t equals = words[i].find('=');
                float value = 0.0f;
                if (equals == std::string::npos || !ParseNumber(words[i].substr(equals + 1), value)) {
                    return fail("expected <action>=<value>, got \"" + words[i] + "\"");
                }
                const std::string name = words[i].substr(0, equals);
                bool declared = false;
                for (const std::string& file_action : file_actions) {
                    declared = declared || file_action == name;
                }
                if (!declared) {
                    return fail("action \"" + name + "\" is used but has no \"action\" line");
                }
                int action_index = 0;
                while (action_names_[static_cast<size_t>(action_index)] != name) {
                    ++action_index;
                }
                events.push_back(ReplayEvent{tick, action_index, value});
            }
        } else if (words[0] == "end") {
            if (words.size() != 2 || !ParseNumber(words[1], tick_count) || tick_count <= last_tick) {
                return fail("expected \"end <tick count>\" with a count above the last tick");
            }
        } else {
            return fail("unknown statement \"" + words[0] + "\"");
        }
    }

    line_number = 0;
    if (!has_header) {
        return fail("the file is empty");
    }
    if (!has_tick_rate) {
        return fail("missing \"ticks_per_second\" line");
    }
    if (tick_count < 0) {
        // A recording cut short by a crash has no "end" line; it lasts until its last change.
        tick_count = last_tick + 1;
    }

    replay_events_ = events;
    replay_cursor_ = 0;
    replay_tick_count_ = tick_count;
    source_ = Source::Replay;
    error.clear();
    return true;
}

void Input::SetFirstTick(std::int64_t tick) {
    if (!ticked_ && tick == first_tick_) {
        return;  // told again (by GameLoop after the program did)
    }
    if (ticked_ || recording_file_ != nullptr) {
        FatalError("Input::SetFirstTick: before the first tick and before recording starts");
    }
    if (tick < 0) {
        FatalError("Input::SetFirstTick: a tick index is not negative");
    }
    first_tick_ = tick;
    next_tick_ = tick;
}

void Input::SetNextTick(std::int64_t tick) {
    if (recording_file_ != nullptr || source_ == Source::Replay) {
        FatalError("Input::SetNextTick: not while recording or replaying: their ticks must go on in order");
    }
    if (tick < 0) {
        FatalError("Input::SetNextTick: a tick index is not negative");
    }
    if (!ticked_) {
        first_tick_ = tick;
    }
    next_tick_ = tick;
}

std::int64_t Input::GetReplayTickCount() const {
    return source_ == Source::Replay ? replay_tick_count_ : 0;
}

bool Input::StartRecording(const char* path, int ticks_per_second, std::string& error) {
    if (ticked_ || recording_file_ != nullptr) {
        FatalError("Input::StartRecording: start one recording, before the first tick");
    }
    if (fopen_s(&recording_file_, path, "wb") != 0 || recording_file_ == nullptr) {
        recording_file_ = nullptr;
        error = std::string("cannot create ") + path;
        return false;
    }

    std::string header = std::string(kFormatName) + " " + std::to_string(kFormatVersion) + "\n";
    header += "ticks_per_second " + std::to_string(ticks_per_second) + "\n";
    if (first_tick_ != 0) {
        header += "first_tick " + std::to_string(first_tick_) + "\n";
    }
    for (const std::string& name : action_names_) {
        header += "action " + name + "\n";
    }
    recording_failed_ = std::fputs(header.c_str(), recording_file_) < 0;
    recorded_values_.assign(action_names_.size(), 0.0f);
    error.clear();
    return true;
}

void Input::WriteRecordedTick(std::int64_t tick_index) {
    std::string line;
    for (size_t i = 0; i < values_.size(); ++i) {
        // Compare bit patterns, so that every change is recorded, including -0 and NaN.
        if (std::memcmp(&values_[i], &recorded_values_[i], sizeof(float)) != 0) {
            line += " " + action_names_[i] + "=" + FormatFloat(values_[i]);
            recorded_values_[i] = values_[i];
        }
    }
    if (line.empty()) {
        return;
    }
    line = "tick " + std::to_string(tick_index) + line + "\n";
    if (std::fputs(line.c_str(), recording_file_) < 0 || std::fflush(recording_file_) != 0) {
        recording_failed_ = true;
    }
}

bool Input::FinishRecording() {
    if (recording_file_ == nullptr) {
        return !recording_failed_;
    }
    const std::string line = "end " + std::to_string(next_tick_) + "\n";
    if (std::fputs(line.c_str(), recording_file_) < 0) {
        recording_failed_ = true;
    }
    if (std::fclose(recording_file_) != 0) {
        recording_failed_ = true;
    }
    recording_file_ = nullptr;
    return !recording_failed_;
}

void Input::ComputeFromDevices(const InputDeviceState& state) {
    for (float& value : values_) {
        value = 0.0f;
    }
    for (const Binding& binding : bindings_) {
        float contribution = 0.0f;
        switch (binding.kind) {
        case BindingKind::Key:
            contribution = state.keys[binding.code] ? binding.value : 0.0f;
            break;
        case BindingKind::MouseButton:
            contribution = state.mouse_buttons[binding.code] ? binding.value : 0.0f;
            break;
        case BindingKind::MouseMotionX:
            contribution = state.mouse_motion_x * binding.value;
            break;
        case BindingKind::MouseMotionY:
            contribution = state.mouse_motion_y * binding.value;
            break;
        case BindingKind::MousePositionX:
            contribution = state.mouse_x * binding.value;
            break;
        case BindingKind::MousePositionY:
            contribution = state.mouse_y * binding.value;
            break;
        case BindingKind::MouseWheel:
            contribution = state.mouse_wheel * binding.value;
            break;
        default:
            contribution = ReadControllerBinding(binding, state);
            break;
        }
        values_[static_cast<size_t>(binding.action)] += contribution;
    }
}

void Input::AdvanceTick(std::int64_t tick_index) {
    if (tick_index != next_tick_) {
        FatalError("Input::AdvanceTick: ticks must be advanced in order, starting at 0 (or at SetFirstTick's)");
    }
    ticked_ = true;
    previous_values_ = values_;

    switch (source_) {
    case Source::None:
        break;
    case Source::Live: {
        InputDeviceState state;
        ReadLiveDeviceState(state);
        ComputeFromDevices(state);
        break;
    }
    case Source::Manual:
        ComputeFromDevices(manual_state_);
        for (size_t i = 0; i < held_values_.size(); ++i) {
            values_[i] += held_values_[i];
        }
        break;
    case Source::Replay:
        // Recorded values stay until the recording changes them. After its end everything is 0.
        if (tick_index >= replay_tick_count_) {
            for (float& value : values_) {
                value = 0.0f;
            }
        }
        while (replay_cursor_ < replay_events_.size() && replay_events_[replay_cursor_].tick <= tick_index) {
            const ReplayEvent& event = replay_events_[replay_cursor_];
            if (tick_index < replay_tick_count_) {
                values_[static_cast<size_t>(event.action)] = event.value;
            }
            ++replay_cursor_;
        }
        break;
    }

    if (recording_file_ != nullptr) {
        WriteRecordedTick(tick_index);
    }
    next_tick_ = tick_index + 1;
}

float Input::GetValue(InputAction action) const {
    return values_[static_cast<size_t>(CheckAction(action, "Input::GetValue"))];
}

bool Input::IsDown(InputAction action) const {
    return GetValue(action) > 0.5f;
}

bool Input::WasPressed(InputAction action) const {
    const size_t index = static_cast<size_t>(CheckAction(action, "Input::WasPressed"));
    return values_[index] > 0.5f && previous_values_[index] <= 0.5f;
}

bool Input::WasReleased(InputAction action) const {
    const size_t index = static_cast<size_t>(CheckAction(action, "Input::WasReleased"));
    return values_[index] <= 0.5f && previous_values_[index] > 0.5f;
}

int Input::GetActionCount() const {
    return static_cast<int>(action_names_.size());
}

const char* Input::GetActionName(InputAction action) const {
    return action_names_[static_cast<size_t>(CheckAction(action, "Input::GetActionName"))].c_str();
}

} // namespace poligon

// Gamepads and joysticks as actions: dead zones, several devices, bindings as text, recording and replay,
// and SDL's own virtual devices read the way real ones are (no hardware needed).
// Usage: gamepad_test OUTPUT_DIRECTORY
#include <cmath>
#include <cstdio>
#include <string>

#include <SDL3/SDL.h>

#include "poligon/core/input.h"
#include "test_support.h"

namespace {

using poligon::GamepadAxis;
using poligon::GamepadButton;

bool Near(float a, float b) {
    return std::abs(a - b) < 1.0e-5f;
}

bool Contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

poligon::InputDeviceState OnePad(float left_x, float left_y) {
    poligon::InputDeviceState state;
    state.gamepads[0].connected = true;
    state.gamepads[0].axes[static_cast<int>(GamepadAxis::LeftX)] = left_x;
    state.gamepads[0].axes[static_cast<int>(GamepadAxis::LeftY)] = left_y;
    return state;
}

// Manual devices: what a binding makes of a controller's state.
void TestBindings() {
    using test::Expect;
    poligon::Input input;
    const poligon::InputAction move_x = input.AddAction("move_x");
    const poligon::InputAction move_y = input.AddAction("move_y");
    const poligon::InputAction jump = input.AddAction("jump");
    const poligon::InputAction fire = input.AddAction("fire");
    const poligon::InputAction second = input.AddAction("second_pad_jump");
    const poligon::InputAction throttle = input.AddAction("throttle");
    const poligon::InputAction trim = input.AddAction("trim");
    const poligon::InputAction pedals = input.AddAction("pedals");
    input.BindGamepadAxis(move_x, GamepadAxis::LeftX);
    input.BindGamepadAxis(move_y, GamepadAxis::LeftY, -1.0f);  // forward is up
    input.BindGamepadButton(jump, GamepadButton::South);
    input.BindKey(jump, poligon::Key::Space);
    input.BindGamepadAxis(fire, GamepadAxis::RightTrigger);
    poligon::ControllerBindingOptions slot_one;
    slot_one.device = 1;
    input.BindGamepadButton(second, GamepadButton::South, 1.0f, slot_one);
    input.BindJoystickAxis(throttle, 2, -1.0f);
    input.BindJoystickHat(trim, 0, poligon::HatDirection::Up, 1.0f);
    input.BindJoystickHat(trim, 0, poligon::HatDirection::Down, -1.0f);
    poligon::ControllerBindingOptions pedal_model;
    pedal_model.joystick_guid = "0300000044044f0000b2000000000000";
    pedal_model.dead_zone = 0.1f;
    input.BindJoystickAxis(pedals, 0, 1.0f, pedal_model);
    input.UseManualDevices();

    int tick = 0;
    const auto step = [&](const poligon::InputDeviceState& state) {
        input.SetDeviceState(state);
        input.AdvanceTick(tick++);
    };

    step(OnePad(0.1f, -0.1f));
    Expect(input.GetValue(move_x) == 0.0f && input.GetValue(move_y) == 0.0f, "a stick inside its dead zone (0.15 by default) is 0");
    step(OnePad(1.0f, 0.0f));
    Expect(input.GetValue(move_x) == 1.0f, "a stick pushed to its edge is 1");
    step(OnePad(0.5f, 0.0f));
    Expect(Near(input.GetValue(move_x), (0.5f - 0.15f) / 0.85f), "what is beyond the dead zone is spread over 0 to 1");
    step(OnePad(0.1f, -0.7f));
    // Length 0.707: beyond the circle, so x keeps its share although it alone is inside 0.15.
    const float length = std::sqrt(0.1f * 0.1f + 0.7f * 0.7f);
    const float kept = (length - 0.15f) / 0.85f;
    Expect(Near(input.GetValue(move_x), 0.1f * kept / length) && Near(input.GetValue(move_y), 0.7f * kept / length),
           "a stick's dead zone is a circle over both axes, not a cross");

    poligon::InputDeviceState two = OnePad(0.0f, 0.0f);
    two.gamepads[1].connected = true;
    two.gamepads[1].buttons[static_cast<int>(GamepadButton::South)] = true;
    two.gamepads[1].axes[static_cast<int>(GamepadAxis::LeftX)] = -0.9f;
    two.gamepads[0].axes[static_cast<int>(GamepadAxis::LeftX)] = 0.3f;
    two.gamepads[0].axes[static_cast<int>(GamepadAxis::RightTrigger)] = 0.03f;
    step(two);
    Expect(input.IsDown(jump) && input.IsDown(second), "a button of any pad, and one of the pad in slot 1");
    Expect(Near(input.GetValue(move_x), -(0.9f - 0.15f) / 0.85f), "with any device the axis pushed furthest wins");
    Expect(input.GetValue(fire) == 0.0f, "a trigger has a dead zone of its own (0.05)");
    two.gamepads[1].buttons[static_cast<int>(GamepadButton::South)] = false;
    two.gamepads[0].buttons[static_cast<int>(GamepadButton::South)] = true;
    step(two);
    Expect(input.IsDown(jump) && !input.IsDown(second), "slot 0's button does not drive a binding of slot 1");
    two.gamepads[1].connected = false;
    two.gamepads[1].axes[static_cast<int>(GamepadAxis::LeftX)] = -1.0f;
    step(two);
    Expect(Near(input.GetValue(move_x), (0.3f - 0.15f) / 0.85f), "a pad that is not connected counts for nothing");

    poligon::InputDeviceState sticks;
    sticks.joysticks[0].connected = true;
    sticks.joysticks[0].axis_count = 3;
    sticks.joysticks[0].hat_count = 1;
    sticks.joysticks[0].axes[2] = -0.25f;
    sticks.joysticks[0].hats[0][static_cast<int>(poligon::HatDirection::Down)] = true;
    sticks.joysticks[0].axes[0] = 0.8f;  // not the pedals' model: their binding leaves it alone
    std::snprintf(sticks.joysticks[0].guid, sizeof(sticks.joysticks[0].guid), "%s", "030000004f04000004b3000000000000");
    sticks.joysticks[1].connected = true;
    sticks.joysticks[1].axis_count = 3;
    sticks.joysticks[1].axes[0] = -0.55f;
    std::snprintf(sticks.joysticks[1].guid, sizeof(sticks.joysticks[1].guid), "%s", "0300000044044f0000b2000000000000");
    step(sticks);
    Expect(input.GetValue(throttle) == 0.25f, "a joystick's axis has no dead zone by default");
    Expect(input.GetValue(trim) == -1.0f, "a hat's direction is a button");
    Expect(Near(input.GetValue(pedals), -(0.55f - 0.1f) / 0.9f), "joystick=GUID takes only that model, with its own dead zone");
    sticks.joysticks[0].axis_count = 2;
    step(sticks);
    Expect(input.GetValue(throttle) == 0.0f, "an axis the device does not have is 0");

    // As text and back.
    const std::string text = input.WriteBindings();
    Expect(Contains(text, "action move_y\ngamepad_axis LeftY -1\n"), "a gamepad axis is written");
    Expect(Contains(text, "gamepad_button South 1 device=1\n"), "a slot is written");
    Expect(Contains(text, "joystick_hat 0 Down -1\n"), "a hat is written");
    Expect(Contains(text, "joystick_axis 0 1 joystick=0300000044044f0000b2000000000000 dead_zone=0.100000001\n"), "a model and a dead zone are written");
    poligon::Input copy;
    for (int i = 0; i < input.GetActionCount(); ++i) {
        copy.AddAction(input.GetActionName(poligon::InputAction{i}));
    }
    std::string error;
    Expect(copy.ReadBindings(text, error) && copy.WriteBindings() == text, "bindings read back are written the same");

    const auto read_error = [&](const std::string& line) {
        poligon::Input other;
        other.AddAction("a");
        std::string message;
        other.ReadBindings("poligon-bindings 1\naction a\n" + line + "\n", message);
        return message;
    };
    Expect(Contains(read_error("gamepad_button Cross 1"), "no gamepad button \"Cross\" (South, East"), "an unknown button names those there are");
    Expect(Contains(read_error("gamepad_axis LeftX 1 dead_zone=1"), "dead_zone=D from 0 to below 1"), "a dead zone of 1 is refused");
    Expect(Contains(read_error("gamepad_axis LeftX 1 joystick=030000004f04000004b3000000000000"), "no option of gamepad_axis"), "a gamepad has no joystick model");
    Expect(Contains(read_error("joystick_button 32 1"), "buttons 0 to 31"), "a button beyond 31");
    Expect(Contains(read_error("joystick_hat 0 Forward 1"), "Up, Right, Down, Left"), "a hat direction that is none");
    Expect(Contains(read_error("joystick_axis 1 1 device=4"), "device=SLOT from 0 to 3"), "a slot beyond 3");
    Expect(Contains(read_error("key W 1 device=0"), "line 3"), "a key takes no options");
    Expect(read_error("joystick_axis 1 0.5 device=2 dead_zone=0.02").empty(), "options in any order");
}

// Recordings hold actions, so a pad replays like a keyboard: the format does not change.
void TestRecording(const std::string& directory) {
    using test::Expect;
    const std::string path = directory + "/gamepad_test_recording.txt";
    float recorded[6] = {};
    {
        poligon::Input input;
        const poligon::InputAction move = input.AddAction("move");
        input.BindGamepadAxis(move, GamepadAxis::LeftX);
        input.UseManualDevices();
        std::string error;
        Expect(input.StartRecording(path.c_str(), 60, error), "recording a pad starts");
        for (int tick = 0; tick < 6; ++tick) {
            input.SetDeviceState(OnePad(0.2f * static_cast<float>(tick), 0.0f));
            input.AdvanceTick(tick);
            recorded[tick] = input.GetValue(move);
        }
        Expect(input.FinishRecording(), "the recording is written");
    }
    poligon::Input input;
    const poligon::InputAction move = input.AddAction("move");
    std::string error;
    Expect(input.StartReplay(path.c_str(), 60, error), "the pad's recording replays");
    bool same = true;
    for (int tick = 0; tick < 6; ++tick) {
        input.AdvanceTick(tick);
        same = same && input.GetValue(move) == recorded[tick];
    }
    Expect(same, "a pad's values come back exactly");
}

// SDL's virtual devices go the way real ones do: found, opened, given a slot, read and let go.
void TestVirtualDevices() {
    using test::Expect;
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        std::printf("FAIL: SDL does not start: %s\n", SDL_GetError());
        ++test::failure_count;
        return;
    }
    SDL_VirtualJoystickDesc pad_desc;
    SDL_INIT_INTERFACE(&pad_desc);
    pad_desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    pad_desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    pad_desc.nbuttons = 15;
    pad_desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1u;
    pad_desc.button_mask = (1u << 15) - 1u;
    pad_desc.name = "Poligon test pad";
    const SDL_JoystickID pad_id = SDL_AttachVirtualJoystick(&pad_desc);

    SDL_VirtualJoystickDesc stick_desc;
    SDL_INIT_INTERFACE(&stick_desc);
    stick_desc.type = SDL_JOYSTICK_TYPE_FLIGHT_STICK;
    stick_desc.naxes = 4;
    stick_desc.nbuttons = 12;
    stick_desc.nhats = 1;
    stick_desc.name = "Poligon test flight stick";
    const SDL_JoystickID stick_id = SDL_AttachVirtualJoystick(&stick_desc);
    Expect(pad_id != 0 && stick_id != 0, "SDL makes two virtual devices");
    Expect(SDL_IsGamepad(pad_id) && !SDL_IsGamepad(stick_id), "SDL knows the pad as a gamepad and the flight stick as none");
    Expect(SDL_GetJoystickTypeForID(stick_id) == SDL_JOYSTICK_TYPE_FLIGHT_STICK, "a flight stick says what it is");

    SDL_Joystick* pad = SDL_OpenJoystick(pad_id);
    SDL_Joystick* stick = SDL_OpenJoystick(stick_id);
    // As in a game, which reads every tick: the devices are opened before they are moved (opening a gamepad
    // puts its triggers at rest).
    SDL_UpdateJoysticks();
    poligon::ReadInputDevices();
    SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTX, SDL_JOYSTICK_AXIS_MAX);
    SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX);
    SDL_SetJoystickVirtualButton(pad, SDL_GAMEPAD_BUTTON_EAST, true);
    SDL_SetJoystickVirtualAxis(stick, 3, -16384);
    SDL_SetJoystickVirtualButton(stick, 7, true);
    SDL_SetJoystickVirtualHat(stick, 0, SDL_HAT_LEFTUP);
    SDL_UpdateJoysticks();

    const poligon::InputDeviceState state = poligon::ReadInputDevices();
    Expect(state.gamepads[0].connected && !state.gamepads[1].connected, "the pad is in slot 0");
    Expect(state.gamepads[0].axes[static_cast<int>(GamepadAxis::LeftX)] == 1.0f, "its stick is read");
    Expect(state.gamepads[0].axes[static_cast<int>(GamepadAxis::RightTrigger)] == 1.0f, "its trigger is read");
    Expect(state.gamepads[0].buttons[static_cast<int>(GamepadButton::East)] && !state.gamepads[0].buttons[static_cast<int>(GamepadButton::South)],
           "its buttons are read");
    const poligon::JoystickState& read_stick = state.joysticks[0];
    Expect(read_stick.connected && read_stick.axis_count == 4 && read_stick.button_count == 12 && read_stick.hat_count == 1,
           "the flight stick is in joystick slot 0 with its axes, buttons and hat");
    Expect(std::string(read_stick.name) == "Poligon test flight stick" && std::string(read_stick.guid).size() == 32, "its name and model");
    Expect(Near(read_stick.axes[3], -16384.0f / 32767.0f) && read_stick.buttons[7], "its axis and button are read");
    Expect(read_stick.hats[0][static_cast<int>(poligon::HatDirection::Up)] && read_stick.hats[0][static_cast<int>(poligon::HatDirection::Left)] &&
               !read_stick.hats[0][static_cast<int>(poligon::HatDirection::Down)],
           "its hat is two directions at once");

    // Live input from them, as a game has it.
    poligon::Input input;
    const poligon::InputAction turn = input.AddAction("turn");
    const poligon::InputAction brake = input.AddAction("brake");
    const poligon::InputAction yaw = input.AddAction("yaw");
    input.BindGamepadAxis(turn, GamepadAxis::LeftX);
    input.BindGamepadButton(brake, GamepadButton::East);
    poligon::ControllerBindingOptions this_model;
    this_model.joystick_guid = read_stick.guid;
    input.BindJoystickAxis(yaw, 3, 2.0f, this_model);
    input.UseLiveDevices();
    input.AdvanceTick(0);
    Expect(input.GetValue(turn) == 1.0f && input.IsDown(brake), "live actions from a pad");
    Expect(Near(input.GetValue(yaw), 2.0f * -16384.0f / 32767.0f), "live action from a flight stick found by its model");

    SDL_CloseJoystick(pad);
    SDL_DetachVirtualJoystick(pad_id);
    SDL_UpdateJoysticks();
    input.AdvanceTick(1);
    Expect(input.GetValue(turn) == 0.0f && !input.IsDown(brake) && input.WasReleased(brake), "a pad taken away lets go of everything");
    Expect(!poligon::ReadInputDevices().gamepads[0].connected, "its slot is free");

    const SDL_JoystickID pad_again = SDL_AttachVirtualJoystick(&pad_desc);
    SDL_UpdateJoysticks();
    Expect(poligon::ReadInputDevices().gamepads[0].connected, "a pad plugged in again takes the free slot");
    SDL_DetachVirtualJoystick(pad_again);
    SDL_CloseJoystick(stick);
    SDL_DetachVirtualJoystick(stick_id);
    SDL_Quit();
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::printf("usage: gamepad_test OUTPUT_DIRECTORY\n");
        return 2;
    }
    TestBindings();
    TestRecording(argv[1]);
    TestVirtualDevices();
    return test::ExitCode();
}

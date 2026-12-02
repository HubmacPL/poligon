// Example: a gamepad and a flight stick as actions, without a window or a device.
// A game with a window calls UseLiveDevices() instead and gets the same values from real devices.
#include <cstdio>
#include <string>

#include "poligon/core/input.h"

int main() {
    poligon::Input input;
    const poligon::InputAction move_x = input.AddAction("move_x");
    const poligon::InputAction move_forward = input.AddAction("move_forward");
    const poligon::InputAction jump = input.AddAction("jump");
    const poligon::InputAction pitch = input.AddAction("pitch");
    const poligon::InputAction trim = input.AddAction("trim");

    // The keyboard and a gamepad drive the same actions; values add up.
    input.BindKey(move_x, poligon::Key::D, 1.0f);
    input.BindKey(move_x, poligon::Key::A, -1.0f);
    input.BindGamepadAxis(move_x, poligon::GamepadAxis::LeftX);
    input.BindGamepadAxis(move_forward, poligon::GamepadAxis::LeftY, -1.0f);  // y is down, as the mouse's
    input.BindKey(jump, poligon::Key::Space);
    input.BindGamepadButton(jump, poligon::GamepadButton::South);

    // A flight stick: axis 1 for pitch with a small dead zone of its own, the hat's up and down for trim.
    poligon::ControllerBindingOptions stick;
    stick.dead_zone = 0.02f;
    input.BindJoystickAxis(pitch, 1, 1.0f, stick);
    input.BindJoystickHat(trim, 0, poligon::HatDirection::Up, 1.0f);
    input.BindJoystickHat(trim, 0, poligon::HatDirection::Down, -1.0f);

    // The same as text, as a game's bindings file or the editor's Keys window has it.
    std::printf("%s", input.WriteBindings().c_str());

    input.UseManualDevices();
    for (int tick = 0; tick < 4; ++tick) {
        poligon::InputDeviceState devices;
        poligon::GamepadState& pad = devices.gamepads[0];
        pad.connected = true;
        pad.axes[static_cast<int>(poligon::GamepadAxis::LeftX)] = 0.1f * static_cast<float>(tick);  // 0.0 and 0.1 are in the dead zone
        pad.axes[static_cast<int>(poligon::GamepadAxis::LeftY)] = -0.8f;
        pad.buttons[static_cast<int>(poligon::GamepadButton::South)] = tick == 2;
        poligon::JoystickState& flight_stick = devices.joysticks[0];
        flight_stick.connected = true;
        flight_stick.axis_count = 3;
        flight_stick.hat_count = 1;
        flight_stick.axes[1] = 0.5f;
        flight_stick.hats[0][static_cast<int>(poligon::HatDirection::Up)] = tick == 3;
        input.SetDeviceState(devices);

        input.AdvanceTick(tick);  // GameLoop does this when GameLoopConfig::input is set
        std::printf("tick %d: move_x=%.3f move_forward=%.3f jump_pressed=%d pitch=%.3f trim=%g\n", tick,
                    static_cast<double>(input.GetValue(move_x)), static_cast<double>(input.GetValue(move_forward)),
                    input.WasPressed(jump) ? 1 : 0, static_cast<double>(input.GetValue(pitch)), static_cast<double>(input.GetValue(trim)));
    }
    return 0;
}

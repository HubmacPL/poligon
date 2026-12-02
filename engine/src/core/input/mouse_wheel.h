#pragma once

// The mouse wheel's turn, which SDL gives only as events: ProcessPlatformEvents adds it, the input takes
// it once per tick (InputDeviceState::mouse_wheel). Inside the core area only.
namespace poligon {

void AddMouseWheel(float notches);
float TakeMouseWheel();

} // namespace poligon

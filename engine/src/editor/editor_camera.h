#pragma once

#include "poligon/debug/free_camera.h"

namespace poligon {

// The editor's view flown with the mouse and the keys, from Dear ImGui's input alone (so that a test
// drives it without a window):
//   right button held   looks around, W/S/A/D fly, E and Q up and down, Shift faster
//   middle button held  looks around
//   arrow keys, or I/K/J/L, U and O, Shift faster, without a button
//   wheel               forward and back
// Keys are left to the windows while text is typed, the mouse while it is not over the picture.
class EditorCamera {
public:
    // Every frame, between ImGui::NewFrame and ImGui::Render (Dear ImGui forgets the wheel after it).
    // `over_picture`: whether the mouse is over the picture the view is shown in.
    void Update(FreeCamera& camera, bool over_picture);
    // While the right button is held W and E fly and are not shortcuts.
    bool IsFlying() const { return flying_; }

private:
    bool flying_ = false;   // the right button went down over the picture
    bool looking_ = false;  // the middle one did
};

} // namespace poligon

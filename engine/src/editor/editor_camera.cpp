#include "editor_camera.h"

#include <initializer_list>

#include <imgui.h>

namespace poligon {

void EditorCamera::Update(FreeCamera& camera) {
    const ImGuiIO& io = ImGui::GetIO();
    // A button counts when it went down over the picture, until it is let go.
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !io.WantCaptureMouse) {
        flying_ = true;
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) && !io.WantCaptureMouse) {
        looking_ = true;
    }
    flying_ = flying_ && ImGui::IsMouseDown(ImGuiMouseButton_Right);
    looking_ = looking_ && ImGui::IsMouseDown(ImGuiMouseButton_Middle);
    if (flying_ || looking_) {
        camera.Turn(-io.MouseDelta.x * 0.2f, -io.MouseDelta.y * 0.2f);
    }
    const float faster = io.KeyShift ? 5.0f : 1.0f;
    if (!io.WantCaptureMouse && io.MouseWheel != 0.0f) {
        camera.Move(io.MouseWheel * 2.0f * faster, 0.0f, 0.0f);
    }
    if (io.WantTextInput || io.KeyCtrl) {
        return;
    }
    const auto axis = [](std::initializer_list<ImGuiKey> positive, std::initializer_list<ImGuiKey> negative) {
        float value = 0.0f;
        for (const ImGuiKey key : positive) {
            value = ImGui::IsKeyDown(key) ? 1.0f : value;
        }
        float against = 0.0f;
        for (const ImGuiKey key : negative) {
            against = ImGui::IsKeyDown(key) ? 1.0f : against;
        }
        return value - against;
    };
    float forward = axis({ImGuiKey_UpArrow, ImGuiKey_I}, {ImGuiKey_DownArrow, ImGuiKey_K});
    float right = axis({ImGuiKey_RightArrow, ImGuiKey_L}, {ImGuiKey_LeftArrow, ImGuiKey_J});
    float up = axis({ImGuiKey_PageUp, ImGuiKey_O}, {ImGuiKey_PageDown, ImGuiKey_U});
    if (flying_) {
        forward += axis({ImGuiKey_W}, {ImGuiKey_S});
        right += axis({ImGuiKey_D}, {ImGuiKey_A});
        up += axis({ImGuiKey_E}, {ImGuiKey_Q});
    }
    const float distance = 8.0f * faster * io.DeltaTime;
    camera.Move(forward * distance, right * distance, up * distance);
}

} // namespace poligon

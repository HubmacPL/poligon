// The editor's camera (engine/src/editor/editor_camera.h): the mouse and the keys given to Dear ImGui
// as events, without a window, and what the view does.
#include <cmath>
#include <cstdio>

#include <imgui.h>

#include "editor_camera.h"
#include "test_support.h"

namespace {

using test::Expect;

poligon::EditorCamera editor_camera;
poligon::FreeCamera camera;
char typed[32] = {};

// A frame with a window in the upper left corner; the rest of the 800 x 600 screen is the picture.
void Frame(int count = 1) {
    for (int i = 0; i < count; ++i) {
        ImGuiIO& io = ImGui::GetIO();
        io.DeltaTime = 0.1f;
        io.DisplaySize = ImVec2(800.0f, 600.0f);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(200.0f, 100.0f));
        ImGui::Begin("window");
        ImGui::InputText("text", typed, sizeof(typed));
        ImGui::End();
        editor_camera.Update(camera, !io.WantCaptureMouse);
        ImGui::Render();
    }
}

void Reset() {
    camera = poligon::FreeCamera();
    camera.position = glm::dvec3(0.0);
}

// Holds the key for half a second and gives how far the view went.
glm::vec3 Hold(ImGuiKey key) {
    Reset();
    ImGui::GetIO().AddKeyEvent(key, true);
    Frame(5);
    ImGui::GetIO().AddKeyEvent(key, false);
    Frame();
    return glm::vec3(camera.position);
}

void Button(int button, bool down) {
    ImGui::GetIO().AddMouseButtonEvent(button, down);
    Frame();
}

} // namespace

int main() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    Frame(3);
    io.AddMousePosEvent(500.0f, 400.0f);  // over the picture
    Frame(2);

    // Turn 0 looks along -Z.
    for (const ImGuiKey key : {ImGuiKey_I, ImGuiKey_UpArrow}) {
        Expect(Hold(key).z < -2.0f, "I and the up arrow fly forward, without a button");
    }
    Expect(Hold(ImGuiKey_K).z > 2.0f && Hold(ImGuiKey_DownArrow).z > 2.0f, "K and the down arrow fly back");
    Expect(Hold(ImGuiKey_L).x > 2.0f && Hold(ImGuiKey_LeftArrow).x < -2.0f, "L flies right, the left arrow left");
    Expect(Hold(ImGuiKey_O).y > 2.0f && Hold(ImGuiKey_U).y < -2.0f, "O flies up, U down");
    Expect(Hold(ImGuiKey_W) == glm::vec3(0.0f) && Hold(ImGuiKey_E) == glm::vec3(0.0f), "W and E alone are tools: they do not fly");

    // The right button held: W, A, S, D, E, Q.
    Reset();
    Button(ImGuiMouseButton_Right, true);
    Expect(editor_camera.IsFlying(), "the right button over the picture flies");
    Expect(Hold(ImGuiKey_W).z < -2.0f && Hold(ImGuiKey_S).z > 2.0f, "W and S fly forward and back");
    Expect(Hold(ImGuiKey_D).x > 2.0f && Hold(ImGuiKey_A).x < -2.0f, "D and A fly right and left");
    Expect(Hold(ImGuiKey_E).y > 2.0f && Hold(ImGuiKey_Q).y < -2.0f, "E and Q fly up and down");
    const float slow = Hold(ImGuiKey_W).z;
    io.AddKeyEvent(ImGuiMod_Shift, true);
    const float fast = Hold(ImGuiKey_W).z;
    io.AddKeyEvent(ImGuiMod_Shift, false);
    Expect(fast < slow * 3.0f, "Shift is faster");
    Reset();
    io.AddMousePosEvent(550.0f, 420.0f);
    Frame(3);  // Dear ImGui takes events of different kinds in frames of their own
    Expect(std::abs(camera.yaw_degrees + 10.0f) < 0.01f && std::abs(camera.pitch_degrees + 4.0f) < 0.01f, "the mouse looks around");
    Button(ImGuiMouseButton_Right, false);
    Expect(!editor_camera.IsFlying(), "let go, it does not");

    // The middle button, the wheel.
    Reset();
    Button(ImGuiMouseButton_Middle, true);
    io.AddMousePosEvent(500.0f, 400.0f);
    Frame(3);
    Expect(std::abs(camera.yaw_degrees - 10.0f) < 0.01f, "the middle button looks around");
    Button(ImGuiMouseButton_Middle, false);
    Reset();
    io.AddMouseWheelEvent(0.0f, 1.0f);
    Frame(2);
    Expect(camera.position.z < -1.0, "the wheel goes forward");

    // Over a window the mouse is the window's; while text is typed the keys are.
    io.AddMousePosEvent(150.0f, 80.0f);
    Frame(2);
    Reset();
    io.AddMouseWheelEvent(0.0f, 1.0f);
    Frame(2);
    Button(ImGuiMouseButton_Right, true);
    Expect(camera.position == glm::dvec3(0.0) && !editor_camera.IsFlying(), "over a window the wheel and the button are the window's");
    Button(ImGuiMouseButton_Right, false);
    Expect(Hold(ImGuiKey_I).z < -2.0f, "keys fly with the mouse over a window too");
    io.AddMousePosEvent(30.0f, 32.0f);
    Frame(2);
    Button(ImGuiMouseButton_Left, true);
    Button(ImGuiMouseButton_Left, false);
    Frame(2);
    Expect(io.WantTextInput && Hold(ImGuiKey_I) == glm::vec3(0.0f), "while text is typed they do not");
    ImGui::DestroyContext();
    return test::ExitCode();
}

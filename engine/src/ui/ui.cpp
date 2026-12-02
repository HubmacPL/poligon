#include "poligon/ui/ui.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <RmlUi/Core.h>
#include <RmlUi/Core/ElementText.h>

#include "poligon/core/fatal_error.h"
#include "poligon/core/image.h"
#include "poligon/render/renderer.h"

namespace poligon {

namespace {

// RmlUi is set up with the first UserInterface and taken down with the last.
int g_users = 0;

// RmlUi's one system interface: game time and translations of the user interface at work, messages to the
// error stream (and kept, so a failed load can say why).
struct UiTimeAndText final : Rml::SystemInterface {
    double time = 0.0;
    const std::map<std::string, std::string>* translations = nullptr;
    std::string last_error;

    double GetElapsedTime() override { return time; }

    // Every "@key" in a text (letters, digits, '_' and '.') whose key is known becomes its translation.
    int TranslateString(Rml::String& translated, const Rml::String& input) override {
        translated.clear();
        int count = 0;
        size_t at = 0;
        while (at < input.size()) {
            const size_t mark = input.find('@', at);
            if (mark == std::string::npos || translations == nullptr) {
                translated += input.substr(at);
                break;
            }
            size_t end = mark + 1;
            while (end < input.size() && (std::isalnum(static_cast<unsigned char>(input[end])) != 0 || input[end] == '_' || input[end] == '.')) {
                ++end;
            }
            while (end > mark + 1 && input[end - 1] == '.') {
                --end;  // a full stop after the key is the sentence's
            }
            const auto found = translations->find(input.substr(mark + 1, end - mark - 1));
            translated += input.substr(at, mark - at);
            if (end > mark + 1 && found != translations->end()) {
                translated += found->second;
                ++count;
            } else {
                translated += input.substr(mark, end - mark);
            }
            at = end > mark ? end : mark + 1;
            if (end == mark + 1) {
                at = mark + 1;
            }
        }
        return count;
    }

    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        if (type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT || type == Rml::Log::LT_WARNING) {
            std::fprintf(stderr, "ui: %s\n", message.c_str());
            if (type != Rml::Log::LT_WARNING) {
                last_error = message;
            }
        }
        return true;
    }
};

UiTimeAndText g_system;

// Draws RmlUi's geometry with the renderer's 2D geometry, its pictures as textures read as they are.
class UiRenderer final : public Rml::RenderInterface {
public:
    explicit UiRenderer(Renderer& renderer) : renderer_(renderer) {}

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override {
        std::vector<Vertex2D> converted(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i) {
            const Rml::Vertex& v = vertices[i];
            converted[i].x = v.position.x;
            converted[i].y = v.position.y;
            converted[i].color[0] = v.colour.red;
            converted[i].color[1] = v.colour.green;
            converted[i].color[2] = v.colour.blue;
            converted[i].color[3] = v.colour.alpha;
            converted[i].u = v.tex_coord.x;
            converted[i].v = v.tex_coord.y;
        }
        const Geometry2DHandle handle =
            renderer_.CreateGeometry2D(converted.data(), static_cast<int>(converted.size()), indices.data(), static_cast<int>(indices.size()));
        return static_cast<Rml::CompiledGeometryHandle>(handle.id);
    }

    // false: a pass outside the frame that only makes what drawing will need (textures are made outside
    // BeginFrame and EndFrame; RmlUi makes a font's glyph pictures when text is first drawn).
    bool drawing = false;

    void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture) override {
        if (!drawing) {
            return;
        }
        renderer_.DrawGeometry2D(Geometry2DHandle{static_cast<std::uint32_t>(geometry)}, glm::vec2(translation.x, translation.y),
                                 TextureHandle{static_cast<std::uint32_t>(texture)}, scissor_on_ ? &scissor_ : nullptr,
                                 has_transform_ ? &transform_ : nullptr);
    }

    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override {
        renderer_.DestroyGeometry2D(Geometry2DHandle{static_cast<std::uint32_t>(geometry)});
    }

    Rml::TextureHandle LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) override {
        Image image;
        std::string error;
        if (!LoadImageFromFile(source.c_str(), image, error)) {
            Rml::Log::Message(Rml::Log::LT_ERROR, "%s", error.c_str());
            return 0;
        }
        // RmlUi draws pictures premultiplied by alpha.
        for (size_t i = 0; i + 3 < image.pixels.size(); i += 4) {
            const unsigned alpha = image.pixels[i + 3];
            for (size_t c = 0; c < 3; ++c) {
                image.pixels[i + c] = static_cast<std::uint8_t>((image.pixels[i + c] * alpha + 127u) / 255u);
            }
        }
        dimensions = Rml::Vector2i(image.width, image.height);
        return MakeTexture(image);
    }

    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions) override {
        Image image;
        image.width = dimensions.x;
        image.height = dimensions.y;
        image.pixels.assign(source.begin(), source.end());
        return MakeTexture(image);
    }

    void ReleaseTexture(Rml::TextureHandle texture) override { renderer_.DestroyTexture(TextureHandle{static_cast<std::uint32_t>(texture)}); }

    void EnableScissorRegion(bool enable) override { scissor_on_ = enable; }

    void SetScissorRegion(Rml::Rectanglei region) override {
        scissor_ = Rect{static_cast<float>(region.Left()), static_cast<float>(region.Top()), static_cast<float>(region.Width()),
                        static_cast<float>(region.Height())};
    }

    void SetTransform(const Rml::Matrix4f* transform) override {
        has_transform_ = transform != nullptr;
        if (transform != nullptr) {
            std::memcpy(&transform_, transform->data(), sizeof(float) * 16);  // both column by column
        }
    }

private:
    Rml::TextureHandle MakeTexture(const Image& image) {
        TextureOptions options;
        options.is_color = false;  // premultiplied values, read as they are
        options.generate_mipmaps = false;
        return static_cast<Rml::TextureHandle>(renderer_.CreateTexture(image, options).id);
    }

    Renderer& renderer_;
    bool scissor_on_ = false;
    Rect scissor_;
    bool has_transform_ = false;
    glm::mat4 transform_{1.0f};
};

// RmlUi's debugger keeps documents of its own in the context it shows ("rmlui-debug-..."): not the game's.
bool IsGameDocument(Rml::ElementDocument* document) {
    return document->GetId().rfind("rmlui-debug", 0) != 0;
}

// The game's documents of a context (not the debugger's).
std::vector<Rml::ElementDocument*> GameDocuments(Rml::Context& context) {
    std::vector<Rml::ElementDocument*> documents;
    for (int i = 0; i < context.GetNumDocuments(); ++i) {
        if (IsGameDocument(context.GetDocument(i))) {
            documents.push_back(context.GetDocument(i));
        }
    }
    return documents;
}

void CollectElements(Rml::Element* element, int depth, std::string& out) {
    if (element == nullptr) {
        return;
    }
    const std::string indent(static_cast<size_t>(depth) * 2, ' ');
    if (const auto* text = dynamic_cast<const Rml::ElementText*>(element)) {
        std::string value = text->GetText();
        std::replace(value.begin(), value.end(), '\n', ' ');
        out += indent + "\"" + value + "\"\n";
        return;
    }
    if (!element->IsVisible()) {
        return;
    }
    const Rml::Vector2f offset = element->GetAbsoluteOffset(Rml::BoxArea::Border);
    const Rml::Vector2f size = element->GetBox().GetSize(Rml::BoxArea::Border);
    char box[96];
    std::snprintf(box, sizeof(box), " box %.0f %.0f %.0f %.0f", static_cast<double>(offset.x), static_cast<double>(offset.y),
                  static_cast<double>(size.x), static_cast<double>(size.y));
    out += indent + element->GetTagName();
    if (!element->GetId().empty()) {
        out += " #" + element->GetId();
    }
    const std::string classes = element->GetClassNames();
    if (!classes.empty()) {
        out += " ." + classes;
    }
    if (element->IsPseudoClassSet("focus")) {
        out += " :focus";
    }
    if (element->IsPseudoClassSet("checked")) {
        out += " :checked";
    }
    out += box;
    out += "\n";
    for (int i = 0; i < element->GetNumChildren(); ++i) {
        CollectElements(element->GetChild(i), depth + 1, out);
    }
}

} // namespace

struct UserInterface::Impl {
    Renderer* renderer = nullptr;
    UiConfig config;
    std::unique_ptr<UiRenderer> render_interface;
    Rml::Context* context = nullptr;
    double time = 0.0;
    std::map<std::string, std::string> translations;
    std::vector<std::pair<std::string, Rml::ElementInstancer*>> replaced;  // tag, what it was before
    glm::vec2 pointer{-1.0f};
    bool pointer_known = false;
    glm::ivec2 picture_size{0};

    // The system interface works for this one.
    void MakeCurrent() {
        g_system.time = time;
        g_system.translations = &translations;
    }

    std::string Resolve(const std::string& path) const {
        const std::filesystem::path given(path);
        return given.is_absolute() || config.folder.empty() ? path : (std::filesystem::path(config.folder) / given).string();
    }

    // After the context's Update, outside the frame: textures and geometry the next Draw needs are made now.
    void Prepare() {
        render_interface->drawing = false;
        context->Render();
    }

    void FitToPicture() {
        const Rml::Vector2i size = picture_size.x > 0 ? Rml::Vector2i(picture_size.x, picture_size.y) : Rml::Vector2i(renderer->GetWidth(), renderer->GetHeight());
        if (context->GetDimensions() != size) {
            context->SetDimensions(size);
        }
        context->SetDensityIndependentPixelRatio(static_cast<float>(size.y) / std::max(config.reference_height, 1.0f));
    }
};

UiActions AddUiActions(Input& input) {
    UiActions actions;
    actions.pointer_x = input.AddAction("ui_pointer_x");
    actions.pointer_y = input.AddAction("ui_pointer_y");
    actions.click = input.AddAction("ui_click");
    actions.scroll = input.AddAction("ui_scroll");
    actions.up = input.AddAction("ui_up");
    actions.down = input.AddAction("ui_down");
    actions.left = input.AddAction("ui_left");
    actions.right = input.AddAction("ui_right");
    actions.accept = input.AddAction("ui_accept");
    actions.back = input.AddAction("ui_back");
    input.BindMousePosition(actions.pointer_x, MouseAxis::X);
    input.BindMousePosition(actions.pointer_y, MouseAxis::Y);
    input.BindMouseButton(actions.click, MouseButton::Left);
    input.BindMouseWheel(actions.scroll);
    input.BindKey(actions.up, Key::Up);
    input.BindKey(actions.down, Key::Down);
    input.BindKey(actions.left, Key::Left);
    input.BindKey(actions.right, Key::Right);
    input.BindGamepadButton(actions.up, GamepadButton::DpadUp);
    input.BindGamepadButton(actions.down, GamepadButton::DpadDown);
    input.BindGamepadButton(actions.left, GamepadButton::DpadLeft);
    input.BindGamepadButton(actions.right, GamepadButton::DpadRight);
    input.BindGamepadAxis(actions.up, GamepadAxis::LeftY, -1.0f);
    input.BindGamepadAxis(actions.down, GamepadAxis::LeftY, 1.0f);
    input.BindGamepadAxis(actions.left, GamepadAxis::LeftX, -1.0f);
    input.BindGamepadAxis(actions.right, GamepadAxis::LeftX, 1.0f);
    input.BindKey(actions.accept, Key::Enter);
    input.BindGamepadButton(actions.accept, GamepadButton::South);
    input.BindKey(actions.back, Key::Escape);
    input.BindGamepadButton(actions.back, GamepadButton::East);
    return actions;
}

UserInterface::UserInterface(Renderer& renderer, const UiConfig& config) : impl_(std::make_unique<Impl>()) {
    Impl& impl = *impl_;
    impl.renderer = &renderer;
    impl.config = config;
    if (g_users++ == 0) {
        Rml::SetSystemInterface(&g_system);
        if (!Rml::Initialise()) {
            FatalError("UserInterface: RmlUi does not start");
        }
    }
    impl.render_interface = std::make_unique<UiRenderer>(renderer);
    impl.context = Rml::CreateContext(config.name, Rml::Vector2i(renderer.GetWidth(), renderer.GetHeight()), impl.render_interface.get());
    if (impl.context == nullptr) {
        FatalError(("UserInterface: cannot make the context \"" + config.name + "\" (is the name taken?)").c_str());
    }
    impl.FitToPicture();
}

UserInterface::~UserInterface() {
    Impl& impl = *impl_;
    Rml::RemoveContext(impl.config.name);
    Rml::ReleaseCompiledGeometry(impl.render_interface.get());
    Rml::ReleaseTextures(impl.render_interface.get());
    Rml::ReleaseRenderManagers();  // this context's is unused now; its render interface goes with this object
    for (auto it = impl.replaced.rbegin(); it != impl.replaced.rend(); ++it) {
        Rml::Factory::RegisterElementInstancer(it->first, it->second);
    }
    if (--g_users == 0) {
        Rml::Shutdown();
    }
}

Rml::Context* UserInterface::GetContext() {
    return impl_->context;
}

bool UserInterface::LoadFont(const std::string& path, bool fallback, std::string& error) {
    g_system.last_error.clear();
    const std::string full = impl_->Resolve(path);
    if (!std::filesystem::exists(full)) {
        error = "no font file " + full;
        return false;
    }
    if (!Rml::LoadFontFace(full, fallback)) {
        error = "cannot read the font " + full + (g_system.last_error.empty() ? "" : ": " + g_system.last_error);
        return false;
    }
    return true;
}

Rml::ElementDocument* UserInterface::LoadDocument(const std::string& path, std::string& error) {
    impl_->MakeCurrent();
    g_system.last_error.clear();
    const std::string full = impl_->Resolve(path);
    if (!std::filesystem::exists(full)) {
        error = "no document " + full;
        return nullptr;
    }
    Rml::ElementDocument* document = impl_->context->LoadDocument(full);
    if (document == nullptr) {
        error = "cannot read " + full + (g_system.last_error.empty() ? "" : ": " + g_system.last_error);
    }
    return document;
}

bool UserInterface::ReloadDocuments(std::string& error) {
    Impl& impl = *impl_;
    impl.MakeCurrent();
    std::vector<std::pair<std::string, bool>> documents;
    for (Rml::ElementDocument* document : GameDocuments(*impl.context)) {
        documents.emplace_back(document->GetSourceURL(), document->IsVisible());
        document->Close();
    }
    impl.context->Update();  // closed documents go at an update
    Rml::Factory::ClearStyleSheetCache();
    Rml::Factory::ClearTemplateCache();
    bool all = true;
    for (const auto& [url, shown] : documents) {
        g_system.last_error.clear();
        Rml::ElementDocument* document = impl.context->LoadDocument(url);
        if (document == nullptr) {
            error = "cannot read " + url + (g_system.last_error.empty() ? "" : ": " + g_system.last_error);
            all = false;
            continue;
        }
        if (shown) {
            document->Show();
        }
    }
    impl.context->Update();
    impl.Prepare();
    return all;
}

void UserInterface::CloseDocuments() {
    for (Rml::ElementDocument* document : GameDocuments(*impl_->context)) {
        document->Close();
    }
    impl_->context->Update();
}

bool UserInterface::LoadTranslations(const std::string& path, std::string& error) {
    const std::string full = impl_->Resolve(path);
    std::ifstream file(full, std::ios::binary);
    if (!file) {
        error = "cannot read " + full;
        return false;
    }
    std::string line;
    int number = 0;
    while (std::getline(file, line)) {
        ++number;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line[start] == '#') {
            continue;
        }
        const size_t equals = line.find('=');
        if (equals == std::string::npos) {
            error = full + ":" + std::to_string(number) + ": expected \"key = text\"";
            return false;
        }
        const auto trim = [](std::string text) {
            const size_t first = text.find_first_not_of(" \t");
            const size_t last = text.find_last_not_of(" \t");
            return first == std::string::npos ? std::string() : text.substr(first, last - first + 1);
        };
        const std::string key = trim(line.substr(0, equals));
        if (key.empty()) {
            error = full + ":" + std::to_string(number) + ": a key before \"=\"";
            return false;
        }
        impl_->translations[key] = trim(line.substr(equals + 1));
    }
    return true;
}

void UserInterface::SetTranslation(const std::string& key, const std::string& text) {
    impl_->translations[key] = text;
}

void UserInterface::Update(const Input& input, const UiActions& actions, double delta_seconds) {
    Impl& impl = *impl_;
    Rml::Context& context = *impl.context;
    impl.time += delta_seconds;
    impl.MakeCurrent();
    impl.FitToPicture();
    const glm::vec2 pointer(input.GetValue(actions.pointer_x), input.GetValue(actions.pointer_y));
    if (!impl.pointer_known || pointer != impl.pointer) {
        context.ProcessMouseMove(static_cast<int>(std::lround(pointer.x)), static_cast<int>(std::lround(pointer.y)), 0);
        impl.pointer = pointer;
        impl.pointer_known = true;
    }
    if (input.WasPressed(actions.click)) {
        context.ProcessMouseButtonDown(0, 0);
    }
    if (input.WasReleased(actions.click)) {
        context.ProcessMouseButtonUp(0, 0);
    }
    const float scroll = input.GetValue(actions.scroll);
    if (scroll != 0.0f) {
        context.ProcessMouseWheel(-scroll, 0);  // the wheel turned away scrolls up
    }
    const std::pair<InputAction, Rml::Input::KeyIdentifier> keys[] = {
        {actions.up, Rml::Input::KI_UP}, {actions.down, Rml::Input::KI_DOWN}, {actions.left, Rml::Input::KI_LEFT}, {actions.right, Rml::Input::KI_RIGHT},
        {actions.back, Rml::Input::KI_ESCAPE}};
    for (const auto& [action, key] : keys) {
        if (input.WasPressed(action)) {
            context.ProcessKeyDown(key, 0);
        }
        if (input.WasReleased(action)) {
            context.ProcessKeyUp(key, 0);
        }
    }
    if (input.WasPressed(actions.accept)) {
        // Accept clicks what has the focus (a button, a box to tick), as a click with the pointer would.
        Rml::Element* focus = context.GetFocusElement();
        if (focus != nullptr && focus != focus->GetOwnerDocument()) {
            focus->Click();
        } else {
            context.ProcessKeyDown(Rml::Input::KI_RETURN, 0);
            context.ProcessKeyUp(Rml::Input::KI_RETURN, 0);
        }
    }
    context.Update();
    impl.Prepare();
}

void UserInterface::Update(double delta_seconds) {
    impl_->time += delta_seconds;
    impl_->MakeCurrent();
    impl_->FitToPicture();
    impl_->context->Update();
    impl_->Prepare();
}

void UserInterface::PrepareDraw() {
    impl_->MakeCurrent();
    impl_->FitToPicture();
    impl_->context->Update();
    impl_->Prepare();
}

void UserInterface::Draw() {
    impl_->MakeCurrent();
    impl_->render_interface->drawing = true;
    impl_->context->Render();
    impl_->render_interface->drawing = false;
}

void UserInterface::SetPictureSize(int width, int height) {
    impl_->picture_size = width > 0 && height > 0 ? glm::ivec2(width, height) : glm::ivec2(0);
    impl_->FitToPicture();
}

bool UserInterface::IsPointerOverElement() const {
    return impl_->context->IsMouseInteracting();
}

std::string UserInterface::DumpElements() const {
    std::string out;
    for (Rml::ElementDocument* document : GameDocuments(*impl_->context)) {
        if (document->IsVisible()) {
            out += "document " + document->GetSourceURL() + "\n";
            CollectElements(document, 1, out);
        }
    }
    return out;
}

bool UserInterface::ClickElement(const std::string& id, std::string& error) {
    Impl& impl = *impl_;
    Rml::Context& context = *impl.context;
    for (Rml::ElementDocument* document : GameDocuments(context)) {
        Rml::Element* element = document->IsVisible() ? document->GetElementById(id) : nullptr;
        if (element == nullptr || !element->IsVisible()) {
            continue;
        }
        impl.MakeCurrent();
        const Rml::Vector2f offset = element->GetAbsoluteOffset(Rml::BoxArea::Border);
        const Rml::Vector2f size = element->GetBox().GetSize(Rml::BoxArea::Border);
        const int x = static_cast<int>(offset.x + size.x * 0.5f);
        const int y = static_cast<int>(offset.y + size.y * 0.5f);
        context.ProcessMouseMove(x, y, 0);
        context.ProcessMouseButtonDown(0, 0);
        context.ProcessMouseButtonUp(0, 0);
        impl.pointer_known = false;  // the actions' pointer takes over again at the next Update
        context.Update();
        impl.Prepare();
        return true;
    }
    error = "no element with the id \"" + id + "\" is shown";
    return false;
}

void UserInterface::RegisterElement(const std::string& tag, Rml::ElementInstancer* instancer) {
    impl_->replaced.emplace_back(tag, Rml::Factory::GetElementInstancer(tag));
    Rml::Factory::RegisterElementInstancer(tag, instancer);
}

} // namespace poligon

// Colliders, lights, cameras and names over the scene.
#include "scene_marks.h"

#include "poligon/world/navigation.h"

#include <algorithm>
#include <cmath>

#include "poligon/assets/assets.h"

namespace poligon {

namespace {

const Color kColliderStatic{0.2f, 0.9f, 0.35f, 1.0f};
const Color kColliderDynamic{1.0f, 0.75f, 0.1f, 1.0f};
const Color kCharacter{0.3f, 0.8f, 1.0f, 1.0f};
const Color kCamera{0.85f, 0.5f, 1.0f, 1.0f};

// A camera's view, for lines: points relative to the camera.
struct View {
    glm::dvec3 position;
    glm::mat4 view;
    float focal = 1.0f;  // pixels
    float near_plane = 0.1f;
    glm::vec2 middle{0.0f};

    View(const Camera& camera, int width, int height)
        : position(camera.position),
          view(glm::lookAt(glm::vec3(0.0f), glm::vec3(glm::normalize(camera.target - camera.position)), camera.up)),
          focal(0.5f * static_cast<float>(height) / std::tan(glm::radians(camera.vertical_fov_degrees) * 0.5f)),
          near_plane(camera.near_plane),
          middle(0.5f * static_cast<float>(width), 0.5f * static_cast<float>(height)) {}

    glm::vec3 ToView(const glm::dvec3& point) const { return glm::vec3(view * glm::vec4(glm::vec3(point - position), 1.0f)); }
    glm::vec2 ToPixel(const glm::vec3& in_view) const {
        return middle + glm::vec2(in_view.x, -in_view.y) * (focal / -in_view.z);
    }
};

struct Lines {
    const View& view;
    std::vector<MarkLine>& lines;
    Color color;

    // A line in the world, cut where it goes behind the camera.
    void Add(const glm::dvec3& from, const glm::dvec3& to) {
        glm::vec3 a = view.ToView(from);
        glm::vec3 b = view.ToView(to);
        if (a.z > -view.near_plane && b.z > -view.near_plane) {
            return;
        }
        if (a.z > -view.near_plane) {
            a = b + (a - b) * ((-view.near_plane - b.z) / (a.z - b.z));
        } else if (b.z > -view.near_plane) {
            b = a + (b - a) * ((-view.near_plane - a.z) / (b.z - a.z));
        }
        lines.push_back({view.ToPixel(a), view.ToPixel(b), color});
    }
};

// A place with its turn, in which shapes are drawn.
struct Frame {
    glm::dvec3 position{0.0};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::dvec3 At(const glm::vec3& local) const { return position + glm::dvec3(rotation * local); }
};

void AddBox(Lines& lines, const Frame& frame, const glm::vec3& low, const glm::vec3& high) {
    const auto corner = [&](int i) { return frame.At({(i & 1) ? high.x : low.x, (i & 2) ? high.y : low.y, (i & 4) ? high.z : low.z}); };
    for (int i = 0; i < 8; ++i) {
        for (const int axis : {1, 2, 4}) {
            if ((i & axis) == 0) {
                lines.Add(corner(i), corner(i | axis));
            }
        }
    }
}

// Part of a circle about `middle`, spanned by two directions.
void AddArc(Lines& lines, const Frame& frame, const glm::vec3& middle, const glm::vec3& x, const glm::vec3& y, float from, float to) {
    const int steps = std::max(4, static_cast<int>(std::ceil((to - from) / 6.2831853f * 32.0f)));
    glm::dvec3 last = frame.At(middle + x * std::cos(from) + y * std::sin(from));
    for (int i = 1; i <= steps; ++i) {
        const float angle = from + (to - from) * static_cast<float>(i) / static_cast<float>(steps);
        const glm::dvec3 next = frame.At(middle + x * std::cos(angle) + y * std::sin(angle));
        lines.Add(last, next);
        last = next;
    }
}

constexpr float kPi = 3.14159265f;

void AddCircle(Lines& lines, const Frame& frame, const glm::vec3& middle, const glm::vec3& x, const glm::vec3& y) {
    AddArc(lines, frame, middle, x, y, 0.0f, 2.0f * kPi);
}

void AddSphere(Lines& lines, const Frame& frame, float radius) {
    const glm::vec3 zero(0.0f);
    AddCircle(lines, frame, zero, {radius, 0.0f, 0.0f}, {0.0f, radius, 0.0f});
    AddCircle(lines, frame, zero, {0.0f, radius, 0.0f}, {0.0f, 0.0f, radius});
    AddCircle(lines, frame, zero, {radius, 0.0f, 0.0f}, {0.0f, 0.0f, radius});
}

void AddCylinder(Lines& lines, const Frame& frame, float half_height, float radius, bool round_ends) {
    const glm::vec3 x(radius, 0.0f, 0.0f);
    const glm::vec3 z(0.0f, 0.0f, radius);
    for (const float y : {-half_height, half_height}) {
        AddCircle(lines, frame, {0.0f, y, 0.0f}, x, z);
    }
    for (const glm::vec3& side : {x, -x, z, -z}) {
        lines.Add(frame.At(side - glm::vec3(0.0f, half_height, 0.0f)), frame.At(side + glm::vec3(0.0f, half_height, 0.0f)));
    }
    if (round_ends) {
        for (const float end : {-1.0f, 1.0f}) {
            for (const glm::vec3& across : {x, z}) {
                AddArc(lines, frame, {0.0f, end * half_height, 0.0f}, across, {0.0f, end * radius, 0.0f}, 0.0f, kPi);
            }
        }
    }
}

void AddCollider(Lines& lines, EditorDocument& document, flecs::entity entity, const WorldTransform& place) {
    const Frame frame{place.position, place.rotation};
    const glm::vec3 scale = glm::abs(place.scale);
    const float across = std::max(scale.x, scale.z);
    if (const Collider* collider = entity.try_get<Collider>()) {
        const RigidBody* body = entity.try_get<RigidBody>();
        lines.color = body != nullptr && body->kind == RigidBodyKind::Dynamic ? kColliderDynamic : kColliderStatic;
        // As Scene makes the bodies.
        switch (collider->shape) {
        case ColliderShape::Box:
            AddBox(lines, frame, -collider->half_size * scale, collider->half_size * scale);
            break;
        case ColliderShape::Sphere:
            AddSphere(lines, frame, collider->radius * std::max(across, scale.y));
            break;
        case ColliderShape::Capsule:
            AddCylinder(lines, frame, collider->half_height * scale.y, collider->radius * across, true);
            break;
        case ColliderShape::Cylinder:
            AddCylinder(lines, frame, collider->half_height * scale.y, collider->radius * across, false);
            break;
        case ColliderShape::Mesh: {
            // The triangles of a model of some thousands would be a blot: its box.
            glm::vec3 low;
            glm::vec3 high;
            if (document.GetDrawnBounds(entity, low, high)) {
                AddBox(lines, frame, low * place.scale, high * place.scale);
            }
            break;
        }
        }
    }
    if (const CharacterController* character = entity.try_get<CharacterController>()) {
        lines.color = kCharacter;
        const float half = std::max(0.0f, 0.5f * character->height - character->radius);
        const Frame upright{place.position + glm::dvec3(0.0, 0.5 * static_cast<double>(character->height), 0.0), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)};
        AddCylinder(lines, upright, half, character->radius, true);
    }
}

void AddLight(Lines& lines, const Light& light, const WorldTransform& place) {
    const Frame frame{place.position, place.rotation};
    const float brightest = std::max({light.color.r, light.color.g, light.color.b, 0.001f});
    lines.color = Color{light.color.r / brightest, light.color.g / brightest, light.color.b / brightest, 1.0f};
    if (light.kind == LightKind::Point) {
        AddSphere(lines, frame, light.range);
        return;
    }
    for (const float degrees : {light.inner_angle_degrees, light.outer_angle_degrees}) {
        const float angle = glm::radians(glm::clamp(degrees, 0.0f, 89.0f));
        const float radius = light.range * std::sin(angle);
        const float forward = light.range * std::cos(angle);
        AddCircle(lines, frame, {0.0f, 0.0f, -forward}, {radius, 0.0f, 0.0f}, {0.0f, radius, 0.0f});
        for (const glm::vec3& side : {glm::vec3(radius, 0.0f, 0.0f), glm::vec3(-radius, 0.0f, 0.0f), glm::vec3(0.0f, radius, 0.0f), glm::vec3(0.0f, -radius, 0.0f)}) {
            lines.Add(frame.position, frame.At(side - glm::vec3(0.0f, 0.0f, forward)));
        }
    }
}

void AddCamera(Lines& lines, const CameraComponent& camera, const WorldTransform& place) {
    const Frame frame{place.position, place.rotation};
    lines.color = kCamera;
    // Its view as far as 3 m, 16 to 9.
    const float far_plane = std::min(3.0f, camera.far_plane);
    const float up = far_plane * std::tan(glm::radians(glm::clamp(camera.vertical_fov_degrees, 1.0f, 170.0f)) * 0.5f);
    const float right = up * 16.0f / 9.0f;
    const glm::vec3 corners[4] = {{-right, -up, -far_plane}, {right, -up, -far_plane}, {right, up, -far_plane}, {-right, up, -far_plane}};
    for (int i = 0; i < 4; ++i) {
        lines.Add(frame.position, frame.At(corners[i]));
        lines.Add(frame.At(corners[i]), frame.At(corners[(i + 1) % 4]));
    }
    // Which side is up.
    lines.Add(frame.At({-right * 0.4f, up, -far_plane}), frame.At({0.0f, up * 1.4f, -far_plane}));
    lines.Add(frame.At({0.0f, up * 1.4f, -far_plane}), frame.At({right * 0.4f, up, -far_plane}));
}

void AddLabel(Marks& marks, EditorDocument& document, flecs::entity entity, const View& view, int width, int height) {
    glm::dvec3 low;
    glm::dvec3 high;
    document.GetWorldBounds(entity, low, high);
    MarkText text;
    text.low = glm::vec2(1.0e9f);
    text.high = glm::vec2(-1.0e9f);
    float nearest = 1.0e9f;
    int in_front = 0;
    for (int corner = 0; corner < 8; ++corner) {
        const glm::dvec3 point((corner & 1) ? high.x : low.x, (corner & 2) ? high.y : low.y, (corner & 4) ? high.z : low.z);
        const glm::vec3 in_view = view.ToView(point);
        if (in_view.z > -view.near_plane) {
            continue;
        }
        ++in_front;
        nearest = std::min(nearest, -in_view.z);
        const glm::vec2 pixel = view.ToPixel(in_view);
        text.low = glm::min(text.low, pixel);
        text.high = glm::max(text.high, pixel);
    }
    if (in_front == 0 || text.high.x < 0.0f || text.high.y < 0.0f || text.low.x > static_cast<float>(width) || text.low.y > static_cast<float>(height)) {
        return;  // not in the picture
    }
    text.low = glm::clamp(text.low, glm::vec2(0.0f), glm::vec2(static_cast<float>(width), static_cast<float>(height)));
    text.high = glm::clamp(text.high, glm::vec2(0.0f), glm::vec2(static_cast<float>(width), static_cast<float>(height)));
    text.entity = document.GetEntityPath(entity);
    text.text = text.entity;
    text.distance = nearest;
    marks.texts.push_back(text);
}

// Texts beside each other: the nearest entity's first, the others below what is taken; those that find no
// room within a few lines stay where they are.
void PlaceLabels(Marks& marks, int width, int height) {
    std::stable_sort(marks.texts.begin(), marks.texts.end(), [](const MarkText& a, const MarkText& b) { return a.distance < b.distance; });
    struct Box {
        glm::vec2 low;
        glm::vec2 high;
    };
    std::vector<Box> taken;
    for (MarkText& text : marks.texts) {
        const glm::vec2 size(7.0f * static_cast<float>(text.text.size()) + 6.0f, 15.0f);
        glm::vec2 at(0.5f * (text.low.x + text.high.x) - 0.5f * size.x, text.low.y - size.y - 2.0f);
        at = glm::clamp(at, glm::vec2(0.0f), glm::max(glm::vec2(0.0f), glm::vec2(static_cast<float>(width), static_cast<float>(height)) - size));
        for (int line = 0; line < 12; ++line) {
            const bool free = std::none_of(taken.begin(), taken.end(), [&](const Box& box) {
                return at.x < box.high.x && at.x + size.x > box.low.x && at.y < box.high.y && at.y + size.y > box.low.y;
            });
            if (free) {
                break;
            }
            at.y += size.y;
        }
        text.position = at;
        taken.push_back({at, at + size});
    }
}

} // namespace

bool ProjectToPicture(const Camera& camera, int width, int height, const glm::dvec3& point, glm::vec2& pixel) {
    const View view(camera, width, height);
    const glm::vec3 in_view = view.ToView(point);
    if (in_view.z > -view.near_plane) {
        return false;
    }
    pixel = view.ToPixel(in_view);
    return true;
}

Marks MakeMarks(EditorDocument& document, const Camera& camera, int width, int height, const MarkSettings& settings) {
    Marks marks;
    if (!settings.colliders && !settings.lights && !settings.cameras && !settings.labels && !settings.paths && !settings.navmesh) {
        return marks;
    }
    const View view(camera, width, height);
    Lines lines{view, marks.lines, Color{}};
    if (settings.navmesh && document.GetScene().GetNavMesh() != nullptr) {
        lines.color = Color{0.2f, 0.75f, 1.0f, 1.0f};
        const std::vector<glm::dvec3> triangles = document.GetScene().GetNavMesh()->GetTriangles();
        int drawn = 0;
        for (size_t i = 0; i + 2 < triangles.size() && drawn < 6000; i += 3) {
            if (glm::length(triangles[i] - camera.position) > 80.0) {
                continue;
            }
            ++drawn;
            for (size_t k = 0; k < 3; ++k) {
                const glm::dvec3 up(0.0, 0.05, 0.0);
                lines.Add(triangles[i + k] + up, triangles[i + (k + 1) % 3] + up);
            }
        }
    }
    for (const flecs::entity entity : document.GetScene().ListEntities(true)) {
        if (settings.selected_only && !document.IsSelected(entity)) {
            continue;
        }
        const WorldTransform place = document.GetWorldTransform(entity);
        if (settings.colliders) {
            AddCollider(lines, document, entity, place);
        }
        if (settings.paths && entity.has<Path>()) {
            lines.color = Color{1.0f, 0.6f, 0.1f, 1.0f};
            const std::vector<glm::dvec3> points = document.GetScene().GetPathPoints(entity);
            for (size_t i = 0; i + 1 < points.size(); ++i) {
                lines.Add(points[i], points[i + 1]);
            }
        }
        if (settings.paths && entity.has<Trigger>()) {
            const Trigger& trigger = entity.get<Trigger>();
            lines.color = Color{1.0f, 0.3f, 0.9f, 1.0f};
            const Frame frame{place.position, place.rotation};
            const glm::vec3 scale = glm::abs(place.scale);
            if (trigger.shape == TriggerShape::Sphere) {
                AddSphere(lines, frame, trigger.radius * std::max({scale.x, scale.y, scale.z}));
            } else {
                const glm::vec3 half = trigger.half_size * scale;
                for (int i = 0; i < 8; ++i) {
                    for (int axis = 0; axis < 3; ++axis) {
                        if ((i & (1 << axis)) == 0) {
                            const auto corner = [&](int at) { return frame.At({(at & 1) ? half.x : -half.x, (at & 2) ? half.y : -half.y, (at & 4) ? half.z : -half.z}); };
                            lines.Add(corner(i), corner(i | (1 << axis)));
                        }
                    }
                }
            }
        }
        if (settings.lights && entity.has<Light>()) {
            AddLight(lines, entity.get<Light>(), place);
        }
        if (settings.cameras && entity.has<CameraComponent>()) {
            AddCamera(lines, entity.get<CameraComponent>(), place);
        }
        if (settings.labels) {
            AddLabel(marks, document, entity, view, width, height);
        }
    }
    PlaceLabels(marks, width, height);
    return marks;
}

void DrawMarkLines(const Marks& marks, Image& picture) {
    const auto put = [&picture](int x, int y, const Color& color) {
        if (x < 0 || y < 0 || x >= picture.width || y >= picture.height) {
            return;
        }
        std::uint8_t* pixel = &picture.pixels[static_cast<size_t>(y * picture.width + x) * 4];
        pixel[0] = static_cast<std::uint8_t>(std::lround(glm::clamp(color.r, 0.0f, 1.0f) * 255.0f));
        pixel[1] = static_cast<std::uint8_t>(std::lround(glm::clamp(color.g, 0.0f, 1.0f) * 255.0f));
        pixel[2] = static_cast<std::uint8_t>(std::lround(glm::clamp(color.b, 0.0f, 1.0f) * 255.0f));
        pixel[3] = 255;
    };
    const glm::vec2 size(static_cast<float>(picture.width), static_cast<float>(picture.height));
    for (const MarkLine& line : marks.lines) {
        // Cut to the picture first: a line from just in front of the camera may be very long.
        glm::vec2 a = line.a;
        const glm::vec2 d = line.b - line.a;
        float from = 0.0f;
        float to = 1.0f;
        bool inside = true;
        for (int axis = 0; axis < 2; ++axis) {
            if (std::abs(d[axis]) < 1.0e-6f) {
                inside = inside && a[axis] >= 0.0f && a[axis] <= size[axis];
                continue;
            }
            const float t0 = (0.0f - a[axis]) / d[axis];
            const float t1 = (size[axis] - a[axis]) / d[axis];
            from = std::max(from, std::min(t0, t1));
            to = std::min(to, std::max(t0, t1));
        }
        if (!inside || from > to) {
            continue;
        }
        const glm::vec2 start = a + d * from;
        const glm::vec2 end = a + d * to;
        const int steps = std::max(1, static_cast<int>(std::ceil(std::max(std::abs(end.x - start.x), std::abs(end.y - start.y)))));
        for (int i = 0; i <= steps; ++i) {
            const glm::vec2 at = start + (end - start) * (static_cast<float>(i) / static_cast<float>(steps));
            put(static_cast<int>(at.x), static_cast<int>(at.y), line.color);
        }
    }
}

} // namespace poligon

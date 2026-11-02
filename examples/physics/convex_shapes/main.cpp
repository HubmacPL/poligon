// Example: a static convex hull and a static compound. The hull is a rock from a list of
// points; the compound is a shed from a list of parts, one body with many shapes; bad data
// gives an invalid handle and a reason, not the end of the program.
#include <cstdio>
#include <vector>

#include "poligon/physics/physics.h"

int main() {
    poligon::PhysicsWorld physics;

    poligon::BodySettings floor;
    floor.position = {0.0, -0.5, 0.0};
    physics.AddBox({20.0f, 0.5f, 20.0f}, floor);

    // A hull: the smallest convex shape around the points, which are relative to the body's
    // position. It may also be dynamic. The default convex radius rounds its corners
    // by up to 5 cm, inside the points.
    const std::vector<glm::vec3> rock = {{-1.0f, 0.0f, -0.8f}, {1.1f, 0.0f, -0.7f}, {0.9f, 0.0f, 1.0f}, {-0.9f, 0.0f, 0.9f},
                                         {-0.4f, 1.2f, -0.2f}, {0.5f, 1.1f, 0.3f},  {0.0f, 0.3f, 0.0f}};
    poligon::BodySettings rock_settings;
    rock_settings.position = {-5.0, 0.0, 0.0};
    const poligon::BodyHandle rock_body = physics.AddConvexHull(rock.data(), static_cast<int>(rock.size()), rock_settings);

    // A compound: one static body from many shapes. Each part has its own position and rotation,
    // relative to the body; capsules and cylinders can also be given by their two end points.
    std::vector<poligon::CompoundPart> shed;
    poligon::CompoundPart wall;
    wall.kind = poligon::ShapeKind::Box;
    wall.half_size = {2.0f, 1.0f, 0.1f};
    wall.position = {0.0f, 1.0f, -2.0f};
    shed.push_back(wall);
    wall.position = {-2.0f, 1.0f, 0.0f};
    wall.rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    shed.push_back(wall);
    shed.push_back(poligon::MakeCylinderPart({1.8f, 0.0f, 1.8f}, {1.8f, 2.0f, 1.8f}, 0.1f));    // a post
    shed.push_back(poligon::MakeCapsulePart({-2.0f, 2.1f, 1.8f}, {2.0f, 2.1f, 1.8f}, 0.08f));   // a beam
    poligon::CompoundPart stone;
    stone.kind = poligon::ShapeKind::Sphere;
    stone.radius = 0.3f;
    stone.position = {0.0f, 0.2f, 0.0f};
    shed.push_back(stone);
    poligon::CompoundPart roof_rock;
    roof_rock.kind = poligon::ShapeKind::ConvexHull;
    roof_rock.points = rock.data();
    roof_rock.point_count = static_cast<int>(rock.size());
    roof_rock.position = {0.0f, 2.2f, 0.0f};
    shed.push_back(roof_rock);
    poligon::BodySettings shed_settings;
    shed_settings.position = {5.0, 0.0, 0.0};
    const poligon::BodyHandle shed_body = physics.AddCompound(shed.data(), static_cast<int>(shed.size()), shed_settings);

    // Bad data is refused: the handle is invalid, the world is unchanged, and the reason can
    // be read. A hull of points on one plane has no inside.
    const std::vector<glm::vec3> flat = {{-1.0f, 0.0f, -1.0f}, {1.0f, 0.0f, -1.0f}, {1.0f, 0.0f, 1.0f}, {-1.0f, 0.0f, 1.0f}};
    const poligon::BodyHandle refused = physics.AddConvexHull(flat.data(), 4, rock_settings);
    if (refused.id == 0) {
        std::printf("refused: %s\n", physics.GetLastShapeError().message.c_str());
    }

    // A character is stopped by the hull like by any body, and rays hit a compound's parts.
    poligon::CharacterSettings walker_settings;
    walker_settings.position = {-5.0, 0.0, 6.0};
    const poligon::CharacterHandle walker = physics.AddCharacter(walker_settings);
    for (int tick = 0; tick < 180; ++tick) {
        physics.SetCharacterInput(walker, {0.0f, 0.0f, -3.0f}, false);
        physics.Step(1.0f / 60.0f);
    }
    const glm::dvec3 ended = physics.GetCharacterPosition(walker);
    const poligon::RayHit hit = physics.CastRay({5.0, 10.0, 1.8}, {0.0f, -1.0f, 0.0f}, 20.0f);
    std::printf("character stopped at z = %.2f by body %u\n", ended.z, rock_body.id);
    std::printf("ray down hit body %u at height %.2f, the shed is body %u\n", hit.body.id, hit.position.y, shed_body.id);
    return rock_body.id != 0 && shed_body.id != 0 && hit.body.id == shed_body.id && ended.z > 0.0 ? 0 : 1;
}

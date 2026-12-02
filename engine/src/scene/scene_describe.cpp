// What components and members are, in words and ranges: what the editor shows as tooltips and an agent
// reads through the editor's "describe". The scene's own are here; a game adds its own with
// Scene::Describe.
#include "scene_internal.h"

namespace poligon {

void Scene::Describe(const std::string& path, const std::string& text, double minimum, double maximum) {
    impl_->descriptions[path] = MemberDescription{text, minimum, maximum};
}

const MemberDescription* Scene::FindDescription(const std::string& path) const {
    const auto found = impl_->descriptions.find(path);
    return found != impl_->descriptions.end() ? &found->second : nullptr;
}

void Scene::Impl::DescribeOwnComponents() {
    const double none = 0.0;
    const double large = 1.0e6;
    const struct {
        const char* path;
        const char* text;
        double minimum;
        double maximum;
    } list[] = {
        {"Transform", "Where the entity is, relative to its parent, or in the world without one.", none, none},
        {"Transform.position", "Meters: x, y (up), z.", none, none},
        {"Transform.rotation", "A quaternion x y z w; 0 0 0 1 is not turned.", none, none},
        {"Transform.scale", "Size in each of the entity's own axes.", none, none},
        {"ModelRenderer", "Draws a cooked model where the entity is, posed by its Animator.", none, none},
        {"ModelRenderer.model", "A model of the asset list, by name; - for none.", none, none},
        {"ModelRenderer.visible", "Drawn at all.", none, none},
        {"ShapeRenderer", "Draws a plain shape in one color: a stand-in before there is a model.", none, none},
        {"ShapeRenderer.shape", "Cube: 1 x 1 x 1 m around the entity. Plane: 1 x 1 m, flat, facing up. Sphere: 1 m across.", none, none},
        {"ShapeRenderer.color", "Red, green, blue, opacity; 0 to 1.", none, none},
        {"ShapeRenderer.visible", "Drawn at all.", none, none},
        {"MaterialOverride", "Materials over what the entity draws: over its model's own, part by part, or over its shape.", none, none},
        {"MaterialOverride.material", "A material by name; - for none.", none, none},
        {"MaterialOverride.part", "The model's material it goes over, by name (spaces as _) or #N; - for all.", none, none},
        {"MaterialOverride.material_2", "A second one, put over after the first.", none, none},
        {"MaterialOverride.part_2", "The part it goes over.", none, none},
        {"MaterialOverride.material_3", "A third one.", none, none},
        {"MaterialOverride.part_3", "The part it goes over.", none, none},
        {"MaterialOverride.material_4", "A fourth one.", none, none},
        {"MaterialOverride.part_4", "The part it goes over.", none, none},
        {"Animator", "Plays the clips of the entity's model.", none, none},
        {"Animator.clip", "The clip playing, by name; - for the rest pose.", none, none},
        {"Animator.time", "Seconds into the clip.", none, none},
        {"Animator.speed", "1 is as made; negative plays backwards.", none, none},
        {"Animator.loop", "Begins again at the end.", none, none},
        {"Animator.fading_clip", "The clip it is fading from (the scene's own state).", none, none},
        {"Animator.fading_time", "Seconds into the clip it is fading from.", none, none},
        {"Animator.fading_speed", "Speed of the clip it is fading from.", none, none},
        {"Animator.fading_loop", "Whether the clip it is fading from begins again.", none, none},
        {"Animator.fade_seconds", "How long the fade lasts.", 0.0, 60.0},
        {"Animator.fade_elapsed", "How long it has lasted.", 0.0, 60.0},
        {"AttachToJoint", "Places the entity at a joint of its parent's model; its Transform is then relative to the joint.", none, none},
        {"AttachToJoint.joint", "The joint by name.", none, none},
        {"RigidBody", "A body in the physics world, of the shape the entity's Collider gives. Only for entities without a parent.", none, none},
        {"RigidBody.kind", "Static never moves; Dynamic falls and is pushed, and moves its entity.", none, none},
        {"RigidBody.mass", "Kilograms, of a dynamic body.", 0.001, large},
        {"RigidBody.friction", "0 slides, 1 grips.", 0.0, 10.0},
        {"RigidBody.bounciness", "0 does not bounce, 1 bounces as high as it fell.", 0.0, 1.0},
        {"RigidBody.velocity", "Meters per second at the start of a dynamic body.", none, none},
        {"Collider", "The shape of the entity's RigidBody, scaled by its Transform's scale.", none, none},
        {"Collider.shape", "Box, Sphere, Capsule, Cylinder, or Mesh: the model's triangles (dynamic: their convex hull).", none, none},
        {"Collider.half_size", "Half the box's size, meters.", none, none},
        {"Collider.radius", "Of the sphere, capsule or cylinder, meters.", 0.001, large},
        {"Collider.half_height", "Half the straight part of the capsule, or of the cylinder, meters.", 0.0, large},
        {"CharacterController", "A walking character: an upright capsule whose feet are at the entity. Only for entities without a parent.", none, none},
        {"CharacterController.height", "Meters, from feet to top.", 0.1, 100.0},
        {"CharacterController.radius", "Meters.", 0.01, 50.0},
        {"CharacterController.max_slope_degrees", "The steepest ground it walks up.", 0.0, 89.0},
        {"CharacterController.step_height", "The highest step it climbs without a jump, meters.", 0.0, 10.0},
        {"CharacterController.jump_speed", "Meters per second upwards.", 0.0, 100.0},
        {"CharacterController.walk_velocity", "Meters per second in the world; set by the game.", none, none},
        {"CharacterController.jump", "Asks for a jump; set by the game.", none, none},
        {"CharacterController.on_ground", "Set by the scene.", none, none},
        {"CharacterController.velocity", "Set by the scene.", none, none},
        {"Light", "A point or spot light at the entity.", none, none},
        {"Light.kind", "Point shines everywhere; Spot along the entity's -Z.", none, none},
        {"Light.color", "Red, green, blue; may be above 1.", none, none},
        {"Light.intensity", "How bright, before the color.", 0.0, large},
        {"Light.range", "Meters after which it ends.", 0.01, 10000.0},
        {"Light.inner_angle_degrees", "Spot: full light within this angle from the axis.", 0.0, 89.0},
        {"Light.outer_angle_degrees", "Spot: no light beyond this angle from the axis.", 0.0, 89.0},
        {"Light.shadows", "Spot: casts shadows.", none, none},
        {"SoundSource", "A sound at the entity, following it.", none, none},
        {"SoundSource.sound", "A sound of the asset list, by name; - for none.", none, none},
        {"SoundSource.volume", "1 is as recorded.", 0.0, 100.0},
        {"SoundSource.loop", "Begins again at the end.", none, none},
        {"SoundSource.play_on_start", "Starts by itself once.", none, none},
        {"SoundSource.positional", "Comes from where the entity is; else the same everywhere.", none, none},
        {"SoundSource.reference_distance", "Meters within which it is at its full volume.", 0.01, 10000.0},
        {"SoundSource.max_distance", "Meters after which it is silent.", 0.01, 100000.0},
        {"SoundSource.delay_by_distance", "Heard later from far away, at the speed of sound.", none, none},
        {"SoundSource.started", "Set by the scene.", none, none},
        {"SoundSource.group", "Whose volume it follows: Effects, Music, Ambience or Interface.", none, none},
        {"SoundSource.pitch", "How fast and high it plays: 2 an octave higher, 0.5 lower.", 0.01, 100.0},
        {"SoundSource.streamed", "Read from its file while it plays (music, long ambience), not decoded at once.", none, none},
        {"CameraComponent", "A camera at the entity, looking along its -Z. The first active one is the scene's.", none, none},
        {"CameraComponent.vertical_fov_degrees", "How much it sees from bottom to top.", 1.0, 170.0},
        {"CameraComponent.near_plane", "Meters to the nearest thing seen.", 0.001, 1000.0},
        {"CameraComponent.far_plane", "Meters to the farthest.", 1.0, 1000000.0},
        {"CameraComponent.active", "Whether it may be the scene's camera.", none, none},
    };
    for (const auto& entry : list) {
        descriptions[entry.path] = MemberDescription{entry.text, entry.minimum, entry.maximum};
    }
}

} // namespace poligon

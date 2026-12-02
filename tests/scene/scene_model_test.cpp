// The scene with cooked assets: a skinned arm whose Animator plays a clip named in the level, a
// rifle stand-in on its "grip" joint (kept by keep_joint) that follows the clip, a looping sound
// at an entity heard from the camera, all drawn once; clips and joints written back by name.
// Usage: scene_model_test d3d12|vulkan OUTPUT_DIRECTORY
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "arm_model.h"
#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
#include "poligon/audio/audio.h"
#include "poligon/render/renderer.h"
#include "poligon/scene/scene.h"
#include "test_support.h"

namespace fs = std::filesystem;
using test::Expect;

namespace {

void WriteBytes(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

// Half a second of a 440 Hz tone, 16-bit mono, 22050 samples a second, as a WAV file.
std::vector<std::uint8_t> MakeToneWav() {
    const int rate = 22050;
    const int count = rate / 2;
    std::vector<std::uint8_t> bytes;
    const auto u32 = [&bytes](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            bytes.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
        }
    };
    const auto u16 = [&bytes](std::uint16_t value) {
        bytes.push_back(static_cast<std::uint8_t>(value));
        bytes.push_back(static_cast<std::uint8_t>(value >> 8));
    };
    bytes.insert(bytes.end(), {'R', 'I', 'F', 'F'});
    u32(static_cast<std::uint32_t>(36 + count * 2));
    bytes.insert(bytes.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    u32(16);
    u16(1);
    u16(1);
    u32(rate);
    u32(rate * 2);
    u16(2);
    u16(16);
    bytes.insert(bytes.end(), {'d', 'a', 't', 'a'});
    u32(static_cast<std::uint32_t>(count * 2));
    for (int i = 0; i < count; ++i) {
        u16(static_cast<std::uint16_t>(static_cast<std::int16_t>(12000.0 * std::sin(2.0 * 3.14159265358979 * 440.0 * i / rate))));
    }
    return bytes;
}

const char* kLevel =
    "entity arm\n"
    "    Transform.position 10 0 0\n"
    "    ModelRenderer.model hands/arm\n"
    "    Animator.clip lift\n"
    "    Animator.loop 0\n"
    "    entity rifle\n"
    "        Transform.scale 0.1 0.1 0.5\n"
    "        ShapeRenderer\n"
    "        AttachToJoint.joint grip\n"
    "    end\n"
    "end\n"
    "entity bird\n"
    "    Transform.position 0 0 -5\n"
    "    SoundSource.sound sounds/tone\n"
    "    SoundSource.loop 1\n"
    "end\n"
    "entity radio\n"
    "    SoundSource.sound sounds/tone\n"
    "    SoundSource.loop 1\n"
    "    SoundSource.positional 0\n"
    "    SoundSource.group Music\n"
    "    SoundSource.pitch 1.5\n"
    "    SoundSource.streamed 1\n"
    "end\n"
    "entity camera\n"
    "    CameraComponent\n"
    "end\n";

} // namespace

int main(int argc, char** argv) {
    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 3 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 3 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: scene_model_test d3d12|vulkan OUTPUT_DIRECTORY\n");
        return 2;
    }
    const fs::path root = fs::path(argv[2]) / (std::string("scene_model_test_") + argv[1]);
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "source", ec);
    std::ofstream(root / "source" / "arm_grip.gltf", std::ios::binary) << MakeArmWithGripGltf();
    WriteBytes(root / "source" / "arm_grip.bin", MakeArmWithGripBin());
    WriteBytes(root / "source" / "tone.wav", MakeToneWav());
    std::ofstream(root / "assets.txt", std::ios::binary)
        << "poligon-assets 1\n\nmodel hands/arm\nsource arm_grip.gltf\nkeep_joint grip\n\nsound sounds/tone\nsource tone.wav\n";

    std::string error;
    poligon::AssetList list;
    Expect(poligon::LoadAssetList((root / "assets.txt").string().c_str(), list, error), "the asset list loads");
    const poligon::CookReport cook =
        poligon::CookAssets(list, (root / "assets.txt").string().c_str(), (root / "source").string().c_str(), (root / "cooked").string().c_str());
    Expect(cook.errors.empty() && cook.cooked == 2, "the arm and the sound are cooked");
    if (!cook.errors.empty()) {
        std::printf("  %s\n", cook.errors[0].c_str());
        return test::ExitCode();
    }

    poligon::RendererConfig config;
    config.width = 64;
    config.height = 64;
    config.headless = true;
    config.backend = backend;
    config.enable_validation = true;
    poligon::Renderer renderer(config);
    poligon::AudioConfig audio_config;
    audio_config.use_device = false;
    poligon::AudioSystem audio(audio_config);
    poligon::AssetLibrary assets;
    Expect(assets.Open((root / "cooked").string().c_str(), error), "the cooked folder opens");
    {
        flecs::world world;
        poligon::RegisterEngineTypes(world);
        poligon::SceneServices services;
        services.renderer = &renderer;
        services.assets = &assets;
        services.audio = &audio;
        poligon::Scene scene(world, services);
        Expect(scene.LoadEntitiesFromText(kLevel, error), "the entities with a model, a clip, a joint and a sound are made");
        if (!error.empty()) {
            std::printf("  %s\n", error.c_str());
        }
        const flecs::entity arm = scene.FindEntity("arm");
        const flecs::entity rifle = scene.FindEntity("rifle");
        Expect(arm && scene.GetModel(arm) != nullptr && arm.get<poligon::Animator>().clip == 0, "the arm's clip is found by name");
        Expect(rifle && rifle.get<poligon::AttachToJoint>().joint == scene.GetModel(arm)->model.skeleton.FindJoint("grip"),
               "the rifle's joint is found by name in its parent's model");

        // Half way through the clip: "grip" is where the clip puts it (as in assets_test), moved
        // with the arm's entity 10 m along x.
        for (int tick = 0; tick < 30; ++tick) {
            world.progress(1.0f / 60.0f);
        }
        const float c = std::cos(glm::radians(45.0f));
        const glm::dvec3 grip_want = glm::dvec3(10.0, 0.0, 0.0) + glm::dvec3(0.15f * c - 0.5f * c, 1.0f + 0.15f * c + 0.5f * c, 0.0f);
        const glm::dvec3 rifle_at = rifle.get<poligon::WorldTransform>().position;
        std::printf("  half way: rifle at (%.4f %.4f %.4f), arm time %.4f\n", rifle_at.x, rifle_at.y, rifle_at.z,
                    static_cast<double>(arm.get<poligon::Animator>().time));
        Expect(glm::length(rifle_at - grip_want) < 2e-3, "the rifle on the grip joint follows the clip");
        Expect(std::abs(rifle.get<poligon::WorldTransform>().scale.z - 0.5f) < 1e-4f, "the rifle keeps its own scale on the joint");

        // The clip and the joint are written back by name.
        const std::string saved = scene.SaveEntities();
        Expect(saved.find("Animator.clip lift\n") != std::string::npos && saved.find("AttachToJoint.joint grip\n") != std::string::npos &&
                   saved.find("ModelRenderer.model hands/arm\n") != std::string::npos,
               "clips, joints and models are written by name");
        Expect(saved.find("Animator.time") != std::string::npos, "the clip's time is written as it has moved on");

        // The sound plays from in front of the camera, in both channels.
        const flecs::entity bird = scene.FindEntity("bird");
        Expect(bird.get<poligon::SoundSource>().started, "the sound started by itself");
        std::vector<float> mixed(2 * 4410);
        audio.Generate(mixed.data(), 4410);
        double left = 0.0;
        double right = 0.0;
        for (size_t i = 0; i < mixed.size(); i += 2) {
            left += std::abs(mixed[i]);
            right += std::abs(mixed[i + 1]);
        }
        std::printf("  the sound in front: left %.2f, right %.2f\n", left, right);
        Expect(left > 1.0 && std::abs(left - right) < 0.05 * left, "a sound in front is heard equally on both sides");
        // The radio plays its sound streamed out of the cooked folder, in the music group.
        Expect(scene.FindEntity("radio").get<poligon::SoundSource>().started && audio.GetStats().streamed_bytes_read > 0, "a streamed sound plays");
        audio.SetGroupVolume(poligon::SoundGroup::Music, 0.0f);
        audio.Generate(mixed.data(), 4410);
        double without_music = 0.0;
        for (size_t i = 0; i < mixed.size(); i += 2) {
            without_music += std::abs(mixed[i]);
        }
        Expect(without_music < 0.9 * left, "the music group's volume takes the radio away");
        Expect(saved.find("SoundSource.group Music\n") != std::string::npos && saved.find("SoundSource.pitch 1.5\n") != std::string::npos &&
                   saved.find("SoundSource.streamed 1\n") != std::string::npos,
               "a sound's group, pitch and streaming are written");

        Expect(scene.PlayAnimation(arm, "lift", 0.0f, true) && !scene.PlayAnimation(arm, "wave"), "PlayAnimation by name");
        Expect(scene.GetJointModelMatrices(arm).size() == scene.GetModel(arm)->model.skeleton.joints.size(),
               "the joints' places for the arm");

        // Drawn once from the camera.
        poligon::Camera camera;
        Expect(scene.GetCamera(camera) && camera.target.z < camera.position.z, "the camera looks along its -Z");
        renderer.BeginFrame(camera, poligon::DirectionalLight{});
        scene.Draw(renderer);
        renderer.EndFrame();
        poligon::Image frame;
        renderer.CaptureFrame(frame);
        Expect(frame.width == 64, "the scene draws");
    }
    // A scene frees what it made on the card (its two plain meshes): scenes made again and again, as the
    // editor's thumbnails and a game's reloads do, take no more memory.
    const std::uint64_t bytes = renderer.GetFrameStats().buffer_bytes;
    for (int i = 0; i < 5; ++i) {
        flecs::world world;
        poligon::RegisterEngineTypes(world);
        poligon::SceneServices services;
        services.renderer = &renderer;
        poligon::Scene scene(world, services);
        Expect(renderer.GetFrameStats().buffer_bytes > bytes, "a scene has meshes on the card");
    }
    Expect(renderer.GetFrameStats().buffer_bytes == bytes, "and frees them");
    return test::ExitCode();
}

#pragma once

// A small skinned arm in glTF for the tests that cook models (assets, scene): its text and its
// binary part, and variants with joints no vertex follows.

#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

// A skinned triangle with two joints, "root" and "arm" (1 m up; the loader adds the scene's
// root above them), and one clip, "lift", that turns the arm by 90 degrees about z in a
// second. Its data is in MakeArmBin's layout.
inline const char* kArmGltf = R"({
  "asset": {"version": "2.0"},
  "scene": 0,
  "scenes": [{"nodes": [0, 1]}],
  "nodes": [
    {"name": "body", "mesh": 0, "skin": 0},
    {"name": "root", "children": [2]},
    {"name": "arm", "translation": [0, 1, 0]}
  ],
  "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "JOINTS_0": 1, "WEIGHTS_0": 2}, "indices": 3}]}],
  "skins": [{"joints": [1, 2], "inverseBindMatrices": 4}],
  "animations": [{"name": "lift", "channels": [{"sampler": 0, "target": {"node": 2, "path": "rotation"}}],
                  "samplers": [{"input": 5, "output": 6, "interpolation": "LINEAR"}]}],
  "buffers": [{"uri": "arm.bin", "byteLength": 272}],
  "bufferViews": [
    {"buffer": 0, "byteOffset": 0, "byteLength": 36},
    {"buffer": 0, "byteOffset": 36, "byteLength": 12},
    {"buffer": 0, "byteOffset": 48, "byteLength": 48},
    {"buffer": 0, "byteOffset": 96, "byteLength": 6},
    {"buffer": 0, "byteOffset": 104, "byteLength": 128},
    {"buffer": 0, "byteOffset": 232, "byteLength": 8},
    {"buffer": 0, "byteOffset": 240, "byteLength": 32}
  ],
  "accessors": [
    {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 2, 0]},
    {"bufferView": 1, "componentType": 5121, "count": 3, "type": "VEC4"},
    {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC4"},
    {"bufferView": 3, "componentType": 5123, "count": 3, "type": "SCALAR"},
    {"bufferView": 4, "componentType": 5126, "count": 2, "type": "MAT4"},
    {"bufferView": 5, "componentType": 5126, "count": 2, "type": "SCALAR", "min": [0], "max": [1]},
    {"bufferView": 6, "componentType": 5126, "count": 2, "type": "VEC4"}
  ]
})";

// The binary part of kArmGltf: positions, joints, weights, indices, inverse bind matrices,
// key times, key rotations.
inline std::vector<std::uint8_t> MakeArmBin() {
    std::vector<std::uint8_t> bytes;
    const auto floats = [&bytes](std::initializer_list<float> values) {
        for (const float value : values) {
            const auto* raw = reinterpret_cast<const std::uint8_t*>(&value);
            bytes.insert(bytes.end(), raw, raw + sizeof(float));
        }
    };
    floats({0, 0, 0, 0, 2, 0, 1, 0, 0});                                // positions
    bytes.insert(bytes.end(), {0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0});    // joints
    floats({1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0});                       // weights
    bytes.insert(bytes.end(), {0, 0, 1, 0, 2, 0, 0, 0});                // indices and 2 bytes of padding
    floats({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});           // root: identity
    floats({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1});          // arm: 1 m down
    floats({0, 1});                                                     // key times
    floats({0, 0, 0, 1, 0, 0, 0.70710678f, 0.70710678f});              // key rotations
    return bytes;
}

// kArmGltf with a third joint in its skin, "eye" under "root", that no vertex follows (as a
// game's simpler level exported with the whole skeleton has). Assimp gives such a joint a
// weight of 0 on vertex 0; it must not get into the skeleton, or this level's skeleton would
// have a joint the full model's lacks. Its inverse bind matrices are three, after MakeArmBin's
// data.
inline std::string MakeArmWithEyeGltf() {
    std::string text = kArmGltf;
    const auto replace = [&text](const std::string& from, const std::string& to) {
        const size_t at = text.find(from);
        if (at == std::string::npos) {
            std::printf("  the test's glTF lacks %s\n", from.c_str());
            text = "not a model";  // loading it then fails the test
            return;
        }
        text.replace(at, from.size(), to);
    };
    replace(R"({"name": "root", "children": [2]})", R"({"name": "root", "children": [2, 3]})");
    replace(R"({"name": "arm", "translation": [0, 1, 0]})",
            R"({"name": "arm", "translation": [0, 1, 0]}, {"name": "eye", "translation": [0, 0.5, 0]})");
    replace(R"("joints": [1, 2])", R"("joints": [1, 2, 3])");
    replace(R"({"uri": "arm.bin", "byteLength": 272})", R"({"uri": "arm_eye.bin", "byteLength": 464})");
    replace(R"({"buffer": 0, "byteOffset": 240, "byteLength": 32})",
            R"({"buffer": 0, "byteOffset": 240, "byteLength": 32}, {"buffer": 0, "byteOffset": 272, "byteLength": 192})");
    replace(R"({"bufferView": 4, "componentType": 5126, "count": 2, "type": "MAT4"})",
            R"({"bufferView": 7, "componentType": 5126, "count": 3, "type": "MAT4"})");
    return text;
}

inline std::vector<std::uint8_t> MakeArmWithEyeBin() {
    std::vector<std::uint8_t> bytes = MakeArmBin();
    const auto floats = [&bytes](std::initializer_list<float> values) {
        for (const float value : values) {
            const auto* raw = reinterpret_cast<const std::uint8_t*>(&value);
            bytes.insert(bytes.end(), raw, raw + sizeof(float));
        }
    };
    floats({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});     // root: identity
    floats({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1});    // arm: 1 m down
    floats({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -0.5f, 0, 1}); // eye: 0.5 m down
    return bytes;
}

// MakeArmWithEyeGltf with a fourth joint, "grip" under "arm", that is not in the skin at all (a
// point a weapon hangs on), and a second channel in the clip that moves "eye" and "grip" 0.3 m
// along x in the second (from (0, 0.5, 0) to (0.3, 0.5, 0) under their parents). Its binary part
// is MakeArmWithEyeBin's and the two keys.
inline std::string MakeArmWithGripGltf() {
    std::string text = MakeArmWithEyeGltf();
    const auto replace = [&text](const std::string& from, const std::string& to) {
        const size_t at = text.find(from);
        if (at == std::string::npos) {
            std::printf("  the test's glTF lacks %s\n", from.c_str());
            text = "not a model";
            return;
        }
        text.replace(at, from.size(), to);
    };
    replace(R"({"name": "arm", "translation": [0, 1, 0]})", R"({"name": "arm", "translation": [0, 1, 0], "children": [4]})");
    replace(R"({"name": "eye", "translation": [0, 0.5, 0]})",
            R"({"name": "eye", "translation": [0, 0.5, 0]}, {"name": "grip", "translation": [0, 0.5, 0]})");
    replace(R"("channels": [{"sampler": 0, "target": {"node": 2, "path": "rotation"}}])",
            R"("channels": [{"sampler": 0, "target": {"node": 2, "path": "rotation"}}, {"sampler": 1, "target": {"node": 3, "path": "translation"}}, {"sampler": 1, "target": {"node": 4, "path": "translation"}}])");
    replace(R"("samplers": [{"input": 5, "output": 6, "interpolation": "LINEAR"}])",
            R"("samplers": [{"input": 5, "output": 6, "interpolation": "LINEAR"}, {"input": 5, "output": 7, "interpolation": "LINEAR"}])");
    replace(R"({"uri": "arm_eye.bin", "byteLength": 464})", R"({"uri": "arm_grip.bin", "byteLength": 488})");
    replace(R"({"buffer": 0, "byteOffset": 272, "byteLength": 192})",
            R"({"buffer": 0, "byteOffset": 272, "byteLength": 192}, {"buffer": 0, "byteOffset": 464, "byteLength": 24})");
    replace(R"({"bufferView": 6, "componentType": 5126, "count": 2, "type": "VEC4"})",
            R"({"bufferView": 6, "componentType": 5126, "count": 2, "type": "VEC4"}, {"bufferView": 8, "componentType": 5126, "count": 2, "type": "VEC3"})");
    return text;
}

inline std::vector<std::uint8_t> MakeArmWithGripBin() {
    std::vector<std::uint8_t> bytes = MakeArmWithEyeBin();
    for (const float value : {0.0f, 0.5f, 0.0f, 0.3f, 0.5f, 0.0f}) {
        const auto* raw = reinterpret_cast<const std::uint8_t*>(&value);
        bytes.insert(bytes.end(), raw, raw + sizeof(float));
    }
    return bytes;
}

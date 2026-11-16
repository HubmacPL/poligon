// Example: sound in the world (poligon/audio/audio.h), mixed into memory and written as a WAV
// file to listen to. A "shot" (a short noise burst made here) is fired 340 m away to the left
// and heard a second later, quieter, from the left; a "bird" (a chirp) sings 3 m to the right
// in a loop; the listener turns half round, and the two change sides.
// Usage: example_sound OUTPUT.wav
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

#include "poligon/audio/audio.h"

namespace {

constexpr int kRate = 48000;

// Mono 16-bit samples as a WAV file's bytes.
std::vector<std::uint8_t> ToWave(const std::vector<float>& samples, int channels) {
    std::vector<std::uint8_t> bytes(44 + samples.size() * 2);
    const auto put32 = [&bytes](size_t at, std::uint32_t value) { std::memcpy(&bytes[at], &value, 4); };
    const auto put16 = [&bytes](size_t at, std::uint16_t value) { std::memcpy(&bytes[at], &value, 2); };
    std::memcpy(&bytes[0], "RIFF", 4);
    put32(4, static_cast<std::uint32_t>(bytes.size() - 8));
    std::memcpy(&bytes[8], "WAVEfmt ", 8);
    put32(16, 16);
    put16(20, 1);
    put16(22, static_cast<std::uint16_t>(channels));
    put32(24, kRate);
    put32(28, static_cast<std::uint32_t>(kRate * 2 * channels));
    put16(32, static_cast<std::uint16_t>(2 * channels));
    put16(34, 16);
    std::memcpy(&bytes[36], "data", 4);
    put32(40, static_cast<std::uint32_t>(samples.size() * 2));
    for (size_t i = 0; i < samples.size(); ++i) {
        const auto value = static_cast<std::int16_t>(std::fmax(-1.0f, std::fmin(1.0f, samples[i])) * 32000.0f);
        std::memcpy(&bytes[44 + i * 2], &value, 2);
    }
    return bytes;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_sound OUTPUT.wav\n");
        return 2;
    }
    // The sounds, made in code: a shot (noise falling away over 0.4 s) and a chirp (0.3 s).
    std::vector<float> shot(static_cast<size_t>(kRate * 0.4f));
    std::uint32_t seed = 1u;
    for (size_t i = 0; i < shot.size(); ++i) {
        seed = seed * 1664525u + 1013904223u;
        shot[i] = (static_cast<float>(seed >> 8) / 8388608.0f - 1.0f) * std::exp(-static_cast<float>(i) / (kRate * 0.06f));
    }
    std::vector<float> chirp(static_cast<size_t>(kRate * 0.6f), 0.0f);
    for (size_t i = 0; i < static_cast<size_t>(kRate * 0.3f); ++i) {
        const float t = static_cast<float>(i) / kRate;
        chirp[i] = 0.4f * std::sin(2.0f * 3.14159265f * (3000.0f + 4000.0f * t) * t) * std::sin(3.14159265f * t / 0.3f);
    }
    poligon::AudioConfig config;
    config.use_device = false;  // into memory, so the example runs anywhere
    config.sample_rate = kRate;
    poligon::AudioSystem audio(config);
    std::string error;
    const std::vector<std::uint8_t> shot_file = ToWave(shot, 1);
    const std::vector<std::uint8_t> chirp_file = ToWave(chirp, 1);
    const poligon::SoundHandle shot_sound = audio.LoadSoundFromMemory(shot_file.data(), shot_file.size(), error);
    const poligon::SoundHandle bird_sound = audio.LoadSoundFromMemory(chirp_file.data(), chirp_file.size(), error);
    if (shot_sound.id == 0 || bird_sound.id == 0) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    audio.SetListener(glm::dvec3(0.0), glm::vec3(0.0f, 0.0f, -1.0f));  // facing north
    poligon::PlaySettings bird;
    bird.positional = true;
    bird.position = glm::dvec3(3.0, 1.0, 0.0);  // east: on the right
    bird.loop = true;
    audio.Play(bird_sound, bird);
    poligon::PlaySettings far_shot;
    far_shot.positional = true;
    far_shot.position = glm::dvec3(-340.0, 0.0, 0.0);  // west: on the left, a second away
    far_shot.delay_by_distance = true;
    far_shot.volume = 40.0f;  // a rifle is loud
    audio.Play(shot_sound, far_shot);

    // Four seconds at 60 ticks a second; after two the listener turns to face south.
    std::vector<float> mixed;
    const int frames_per_tick = kRate / 60;
    for (int tick = 0; tick < 240; ++tick) {
        if (tick == 120) {
            audio.SetListener(glm::dvec3(0.0), glm::vec3(0.0f, 0.0f, 1.0f));
        }
        audio.Update(1.0f / 60.0f);
        std::vector<float> block(static_cast<size_t>(frames_per_tick) * 2);
        audio.Generate(block.data(), frames_per_tick);
        mixed.insert(mixed.end(), block.begin(), block.end());
    }
    const std::vector<std::uint8_t> out = ToWave(mixed, 2);
    std::ofstream(argv[1], std::ios::binary).write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    std::printf("saved %s (4 s, stereo)\n", argv[1]);
    return 0;
}

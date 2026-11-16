// Checks sound (poligon/audio/audio.h) mixed into memory, without a device: a tone written as a
// WAV file here and played
// - plainly: equal in both channels;
// - from 5 m to the listener's left: louder in the left channel than in the right, and to the
//   right the other way round; turning the listener a half turn swaps them;
// - from 20 m: a quarter as loud as from 5 m (inverse distance from reference 1 m), and beyond
//   max_distance silent;
// - from 343 m with delay_by_distance: silent until a second of Update time has passed;
// - looped it plays on past its length; stopped it falls silent; a short sound ends by itself;
// - read from memory, and cooked from the asset list ("sound") and read back by name;
// - an AudioSystem asked for a device works whether or not this machine has one.
// Usage: audio_test [OUTPUT_FOLDER]
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
#include "poligon/audio/audio.h"
#include "test_support.h"

namespace {

constexpr int kRate = 48000;

// A 440 Hz tone, mono 16-bit PCM, as a WAV file's bytes.
std::vector<std::uint8_t> MakeToneWave(float seconds) {
    const int frames = static_cast<int>(seconds * kRate);
    std::vector<std::uint8_t> bytes(44 + static_cast<size_t>(frames) * 2);
    const auto put32 = [&bytes](size_t at, std::uint32_t value) { std::memcpy(&bytes[at], &value, 4); };
    const auto put16 = [&bytes](size_t at, std::uint16_t value) { std::memcpy(&bytes[at], &value, 2); };
    std::memcpy(&bytes[0], "RIFF", 4);
    put32(4, static_cast<std::uint32_t>(bytes.size() - 8));
    std::memcpy(&bytes[8], "WAVEfmt ", 8);
    put32(16, 16);
    put16(20, 1);  // PCM
    put16(22, 1);  // mono
    put32(24, kRate);
    put32(28, kRate * 2);
    put16(32, 2);
    put16(34, 16);
    std::memcpy(&bytes[36], "data", 4);
    put32(40, static_cast<std::uint32_t>(frames * 2));
    for (int i = 0; i < frames; ++i) {
        const auto sample = static_cast<std::int16_t>(std::sin(2.0 * 3.14159265358979 * 440.0 * i / kRate) * 16000.0);
        std::memcpy(&bytes[44 + static_cast<size_t>(i) * 2], &sample, 2);
    }
    return bytes;
}

struct Loudness {
    double left = 0.0;
    double right = 0.0;
};

// The root mean square of each channel over the next `seconds`.
Loudness Listen(poligon::AudioSystem& audio, float seconds) {
    const int frames = static_cast<int>(seconds * static_cast<float>(audio.GetSampleRate()));
    std::vector<float> samples(static_cast<size_t>(frames) * 2);
    audio.Generate(samples.data(), frames);
    Loudness loudness;
    for (int i = 0; i < frames; ++i) {
        loudness.left += samples[static_cast<size_t>(i) * 2] * samples[static_cast<size_t>(i) * 2];
        loudness.right += samples[static_cast<size_t>(i) * 2 + 1] * samples[static_cast<size_t>(i) * 2 + 1];
    }
    loudness.left = std::sqrt(loudness.left / frames);
    loudness.right = std::sqrt(loudness.right / frames);
    return loudness;
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;
    const std::filesystem::path folder = argc > 1 ? std::filesystem::path(argv[1]) / "audio_test" : std::filesystem::path("audio_test");
    std::filesystem::create_directories(folder / "source");
    const std::vector<std::uint8_t> tone = MakeToneWave(2.0f);
    const std::filesystem::path wave_path = folder / "source" / "tone.wav";
    std::ofstream(wave_path, std::ios::binary).write(reinterpret_cast<const char*>(tone.data()), static_cast<std::streamsize>(tone.size()));

    poligon::AudioConfig config;
    config.use_device = false;
    config.sample_rate = kRate;
    poligon::AudioSystem audio(config);
    Expect(!audio.HasDevice(), "asked for none, there is no device");
    std::string error;
    const poligon::SoundHandle sound = audio.LoadSound(wave_path.string().c_str(), error);
    Expect(sound.id != 0, "a WAV file loads");
    if (sound.id == 0) {
        std::printf("  %s\n", error.c_str());
        return test::ExitCode();
    }
    Expect(std::fabs(audio.GetSoundDuration(sound) - 2.0f) < 0.01f, "its length is 2 s");
    audio.SetListener(glm::dvec3(10.0, 0.0, 10.0), glm::vec3(0.0f, 0.0f, -1.0f));  // facing north (-z)

    // Plain.
    poligon::VoiceHandle voice = audio.Play(sound);
    const Loudness plain = Listen(audio, 0.2f);
    audio.Stop(voice);
    std::printf("  plain: left %.4f, right %.4f\n", plain.left, plain.right);
    Expect(plain.left > 0.05 && std::fabs(plain.left - plain.right) < 0.01 * plain.left, "a plain sound is equal in both channels");

    // From the left and from the right, 5 m away.
    poligon::PlaySettings at;
    at.positional = true;
    at.position = glm::dvec3(5.0, 0.0, 10.0);  // 5 m west: on the left
    voice = audio.Play(sound, at);
    const Loudness left = Listen(audio, 0.2f);
    audio.SetVoicePosition(voice, glm::dvec3(15.0, 0.0, 10.0));  // 5 m east: on the right
    const Loudness right = Listen(audio, 0.2f);
    audio.SetListener(glm::dvec3(10.0, 0.0, 10.0), glm::vec3(0.0f, 0.0f, 1.0f));  // turned to face south
    const Loudness turned = Listen(audio, 0.2f);
    audio.SetListener(glm::dvec3(10.0, 0.0, 10.0), glm::vec3(0.0f, 0.0f, -1.0f));
    std::printf("  5 m left: %.4f / %.4f; 5 m right: %.4f / %.4f; right after a half turn: %.4f / %.4f\n", left.left, left.right,
                right.left, right.right, turned.left, turned.right);
    Expect(left.left > 2.0 * left.right, "a sound on the left is louder in the left channel");
    Expect(right.right > 2.0 * right.left, "on the right, in the right channel");
    Expect(turned.left > 2.0 * turned.right, "a half turn swaps the sides");

    // Farther: from 20 m a quarter of 5 m's loudness; beyond max_distance nothing.
    audio.SetVoicePosition(voice, glm::dvec3(30.0, 0.0, 10.0));
    const Loudness far = Listen(audio, 0.2f);
    const double ratio = far.right / right.right;
    std::printf("  20 m against 5 m: %.3f (0.25)\n", ratio);
    Expect(std::fabs(ratio - 0.25) < 0.02, "four times farther, a quarter as loud");
    audio.SetVoicePosition(voice, glm::dvec3(1000.0, 0.0, 10.0));
    const Loudness beyond = Listen(audio, 0.2f);
    Expect(beyond.left + beyond.right < 1e-6, "beyond max_distance silent");
    audio.Stop(voice);

    // Late by the time sound travels: 343 m, a second.
    poligon::PlaySettings thunder = at;
    thunder.position = glm::dvec3(10.0, 0.0, 10.0 - 343.0);
    thunder.delay_by_distance = true;
    voice = audio.Play(sound, thunder);
    bool silent_before = true;
    for (int tick = 0; tick < 59; ++tick) {
        audio.Update(1.0f / 60.0f);
        const Loudness heard = Listen(audio, 1.0f / 60.0f);
        silent_before = silent_before && heard.left + heard.right < 1e-6;
    }
    Expect(silent_before && audio.IsPlaying(voice), "343 m away it waits, silent, for almost a second");
    audio.Update(2.0f / 60.0f);
    const Loudness after = Listen(audio, 0.1f);
    std::printf("  343 m away after a second: %.5f\n", after.left);
    Expect(after.left > 1e-4, "then it is heard");
    audio.Stop(voice);

    // Loop, stop, end.
    poligon::PlaySettings looped;
    looped.loop = true;
    voice = audio.Play(sound, looped);
    Listen(audio, 2.5f);
    audio.Update(2.5f);
    Expect(audio.IsPlaying(voice) && Listen(audio, 0.1f).left > 0.05, "a looped sound plays on past its length");
    audio.Stop(voice);
    audio.Update(0.0f);
    Expect(!audio.IsPlaying(voice) && Listen(audio, 0.1f).left < 1e-6, "stopped, it falls silent");
    voice = audio.Play(sound);
    Listen(audio, 2.1f);
    audio.Update(2.1f);
    Expect(!audio.IsPlaying(voice), "a sound that does not loop ends by itself");

    // From memory, and through the cooker.
    const poligon::SoundHandle from_memory = audio.LoadSoundFromMemory(tone.data(), tone.size(), error);
    Expect(from_memory.id != 0 && std::fabs(audio.GetSoundDuration(from_memory) - 2.0f) < 0.01f, "a WAV file loads from memory");
    {
        std::ofstream list(folder / "assets.txt");
        list << "poligon-assets 1\nsound sfx/tone\nsource tone.wav\n";
    }
    poligon::AssetList list;
    const bool listed = poligon::LoadAssetList((folder / "assets.txt").string().c_str(), list, error);
    const poligon::CookReport report = listed ? poligon::CookAssets(list, (folder / "assets.txt").string().c_str(),
                                                                    (folder / "source").string().c_str(), (folder / "cooked").string().c_str())
                                              : poligon::CookReport{};
    if (!listed || !report.errors.empty()) {
        std::printf("  %s\n", listed ? report.errors[0].c_str() : error.c_str());
    }
    Expect(listed && report.errors.empty() && std::filesystem::exists(folder / "cooked" / "sfx" / "tone.wav"),
           "the asset list's sound is cooked as sfx/tone.wav");
    poligon::AssetLibrary library;
    std::vector<std::uint8_t> bytes;
    Expect(library.Open((folder / "cooked").string().c_str(), error) && library.ReadFile("sfx/tone.wav", bytes) &&
               audio.LoadSoundFromMemory(bytes.data(), bytes.size(), error).id != 0,
           "and read back by name and loaded");

    // With a device asked for: works with one or without.
    poligon::AudioSystem device_audio;
    const poligon::SoundHandle device_sound = device_audio.LoadSoundFromMemory(tone.data(), tone.size(), error);
    const poligon::VoiceHandle device_voice = device_audio.Play(device_sound);
    device_audio.Update(0.1f);
    device_audio.Stop(device_voice);
    std::printf("  an output device on this machine: %s\n", device_audio.HasDevice() ? "yes" : "no");
    Expect(device_sound.id != 0, "an AudioSystem asked for a device works with or without one");
    return test::ExitCode();
}

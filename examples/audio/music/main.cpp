// Example: a long sound streamed while it plays, groups with volumes of their own, and a tone whose pitch
// follows a value, as a glider's variometer beeps higher the faster it climbs. Mixed into memory and written
// as a WAV file to listen to.
// Usage: example_music FOLDER   (writes FOLDER/example_music_source.wav, the "music", and FOLDER/example_music.wav)
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "poligon/audio/audio.h"

namespace {

constexpr int kRate = 48000;

// 16-bit samples as a WAV file's bytes.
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

bool WriteFile(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(file);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_music FOLDER\n");
        return 2;
    }
    const std::string folder = argv[1];

    // "Music": 30 s of slow chords, as a file a game would ship (an OGG in a real one).
    std::vector<float> music(30 * kRate);
    for (size_t i = 0; i < music.size(); ++i) {
        const double t = static_cast<double>(i) / kRate;
        const double root = (static_cast<int>(t / 2.0) % 2 == 0) ? 220.0 : 196.0;
        music[i] = static_cast<float>(0.15 * (std::sin(6.2831853 * root * t) + std::sin(6.2831853 * root * 1.25 * t) + std::sin(6.2831853 * root * 1.5 * t)));
    }
    const std::string music_path = folder + "/example_music_source.wav";
    // A short beep for the variometer, looped.
    std::vector<float> beep(kRate / 10);
    for (size_t i = 0; i < beep.size(); ++i) {
        beep[i] = i < beep.size() / 2 ? static_cast<float>(0.5 * std::sin(6.2831853 * 700.0 * static_cast<double>(i) / kRate)) : 0.0f;
    }
    if (!WriteFile(music_path, ToWave(music, 1))) {
        std::fprintf(stderr, "cannot write %s\n", music_path.c_str());
        return 1;
    }
    const std::vector<std::uint8_t> beep_wave = ToWave(beep, 1);

    poligon::AudioConfig config;
    config.use_device = false;  // into memory, to write a file; a game leaves the default
    config.sample_rate = kRate;
    poligon::AudioSystem audio(config);
    std::string error;
    const poligon::SoundHandle theme = audio.LoadStreamedSound(music_path.c_str(), error);
    const poligon::SoundHandle variometer = audio.LoadSoundFromMemory(beep_wave.data(), beep_wave.size(), error);
    if (theme.id == 0 || variometer.id == 0) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    poligon::PlaySettings music_settings;
    music_settings.group = poligon::SoundGroup::Music;
    music_settings.loop = true;
    music_settings.fade_in_seconds = 1.0f;
    audio.Play(theme, music_settings);
    poligon::PlaySettings beep_settings;
    beep_settings.group = poligon::SoundGroup::Interface;
    beep_settings.loop = true;
    const poligon::VoiceHandle beeping = audio.Play(variometer, beep_settings);

    // Eight seconds, a tick at a time: the climb rate goes from -2 to +4 m/s and the beep follows it; the music
    // is turned down to a quarter half way, as a settings menu would.
    const int ticks_per_second = 60;
    const int frames_per_tick = kRate / ticks_per_second;
    std::vector<float> mixed;
    for (int tick = 0; tick < 8 * ticks_per_second; ++tick) {
        const float seconds = static_cast<float>(tick) / ticks_per_second;
        const float climb = -2.0f + 6.0f * seconds / 8.0f;
        audio.SetVoicePitch(beeping, std::pow(2.0f, climb / 4.0f));  // an octave higher for every 4 m/s
        if (tick == 4 * ticks_per_second) {
            audio.SetGroupVolume(poligon::SoundGroup::Music, 0.25f);
        }
        audio.Update(1.0f / ticks_per_second);
        std::vector<float> stereo(static_cast<size_t>(frames_per_tick) * 2);
        audio.Generate(stereo.data(), frames_per_tick);
        mixed.insert(mixed.end(), stereo.begin(), stereo.end());
    }
    const poligon::AudioStats stats = audio.GetStats();
    std::printf("voices %d, decoded in memory %llu bytes, read from the music's file %llu of %zu bytes\n", stats.voices,
                static_cast<unsigned long long>(stats.decoded_bytes), static_cast<unsigned long long>(stats.streamed_bytes_read), music.size() * 2 + 44);
    const std::string out = folder + "/example_music.wav";
    if (!WriteFile(out, ToWave(mixed, 2))) {
        std::fprintf(stderr, "cannot write %s\n", out.c_str());
        return 1;
    }
    std::printf("wrote %s\n", out.c_str());
    return 0;
}

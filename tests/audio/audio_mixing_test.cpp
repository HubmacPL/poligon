// Long sounds streamed while they play, groups with volumes of their own, pausing a group, pitch and fading
// in, all mixed into memory without a device:
// - a streamed 60 s tone sounds the same as the same tone decoded (sample for sample), from a file of its own
//   and from a part of a bigger file, and keeps only what it has read so far: after 1 s of playing, a few
//   percent of the file, and nothing of it decoded in memory;
// - a streamed sound loops and two voices of it play at once;
// - the music group at 0.5 and the master at 0.5 give a quarter; other groups stay as they were;
// - a paused group falls silent and goes on where it was; a delayed voice waits while its group is paused;
// - pitch 2 doubles the tone's frequency (zero crossings), also changed while it plays;
// - a fade-in rises from silence;
// - a sound cooked from the asset list and packed into an archive is streamed out of the archive.
// Usage: audio_mixing_test [OUTPUT_FOLDER]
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

// A tone, mono 16-bit PCM, as a WAV file's bytes.
std::vector<std::uint8_t> MakeToneWave(float seconds, double frequency, int rate = kRate) {
    const int frames = static_cast<int>(seconds * static_cast<float>(rate));
    std::vector<std::uint8_t> bytes(44 + static_cast<size_t>(frames) * 2);
    const auto put32 = [&bytes](size_t at, std::uint32_t value) { std::memcpy(&bytes[at], &value, 4); };
    const auto put16 = [&bytes](size_t at, std::uint16_t value) { std::memcpy(&bytes[at], &value, 2); };
    std::memcpy(&bytes[0], "RIFF", 4);
    put32(4, static_cast<std::uint32_t>(bytes.size() - 8));
    std::memcpy(&bytes[8], "WAVEfmt ", 8);
    put32(16, 16);
    put16(20, 1);  // PCM
    put16(22, 1);  // mono
    put32(24, static_cast<std::uint32_t>(rate));
    put32(28, static_cast<std::uint32_t>(rate * 2));
    put16(32, 2);
    put16(34, 16);
    std::memcpy(&bytes[36], "data", 4);
    put32(40, static_cast<std::uint32_t>(frames * 2));
    for (int i = 0; i < frames; ++i) {
        const auto sample = static_cast<std::int16_t>(std::sin(2.0 * 3.14159265358979 * frequency * i / rate) * 16000.0);
        std::memcpy(&bytes[44 + static_cast<size_t>(i) * 2], &sample, 2);
    }
    return bytes;
}

void WriteBytes(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

std::vector<float> Mix(poligon::AudioSystem& audio, float seconds) {
    const int frames = static_cast<int>(seconds * static_cast<float>(audio.GetSampleRate()));
    std::vector<float> samples(static_cast<size_t>(frames) * 2);
    audio.Generate(samples.data(), frames);
    return samples;
}

double Loudness(const std::vector<float>& stereo) {
    double sum = 0.0;
    for (size_t i = 0; i < stereo.size(); i += 2) {
        sum += static_cast<double>(stereo[i]) * stereo[i];
    }
    return std::sqrt(sum / static_cast<double>(stereo.size() / 2));
}

// How many times a second the left channel goes from below zero to zero or above.
double Frequency(const std::vector<float>& stereo) {
    int crossings = 0;
    for (size_t i = 2; i < stereo.size(); i += 2) {
        crossings += stereo[i - 2] < 0.0f && stereo[i] >= 0.0f ? 1 : 0;
    }
    return crossings / (static_cast<double>(stereo.size() / 2) / kRate);
}

poligon::AudioConfig IntoMemory() {
    poligon::AudioConfig config;
    config.use_device = false;
    config.sample_rate = kRate;
    return config;
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;
    const std::filesystem::path folder = argc > 1 ? std::filesystem::path(argv[1]) / "audio_mixing_test" : std::filesystem::path("audio_mixing_test");
    std::filesystem::create_directories(folder / "source");
    const std::vector<std::uint8_t> long_tone = MakeToneWave(60.0f, 440.0);
    const std::filesystem::path long_path = folder / "long_tone.wav";
    WriteBytes(long_path, long_tone);
    // The same tone inside a bigger file, as a sound lies in an archive.
    std::vector<std::uint8_t> packed(1000, 0xAB);
    packed.insert(packed.end(), long_tone.begin(), long_tone.end());
    packed.insert(packed.end(), 3000, 0xCD);
    const std::filesystem::path packed_path = folder / "packed.bin";
    WriteBytes(packed_path, packed);
    std::string error;

    // Streamed and decoded give the same samples.
    {
        poligon::AudioSystem decoded_audio(IntoMemory());
        poligon::AudioSystem streamed_audio(IntoMemory());
        poligon::AudioSystem part_audio(IntoMemory());
        const poligon::SoundHandle decoded = decoded_audio.LoadSoundFromMemory(long_tone.data(), long_tone.size(), error);
        const poligon::SoundHandle streamed = streamed_audio.LoadStreamedSound(long_path.string().c_str(), error);
        const poligon::SoundHandle part = part_audio.LoadStreamedSound(packed_path.string().c_str(), 1000, long_tone.size(), error);
        Expect(decoded.id != 0 && streamed.id != 0 && part.id != 0, "a long sound loads decoded, streamed, and streamed from a part of a file");
        if (streamed.id == 0 || part.id == 0) {
            std::printf("  %s\n", error.c_str());
            return test::ExitCode();
        }
        Expect(streamed_audio.IsStreamed(streamed) && !decoded_audio.IsStreamed(decoded), "it says how it was loaded");
        Expect(std::fabs(streamed_audio.GetSoundDuration(streamed) - 60.0f) < 0.01f && std::fabs(part_audio.GetSoundDuration(part) - 60.0f) < 0.01f,
               "a streamed sound knows its length");
        Expect(streamed_audio.GetStats().streamed_bytes_read == 0 && streamed_audio.GetStats().decoded_bytes == 0,
               "loading reads nothing it counts and decodes nothing");
        Expect(decoded_audio.GetStats().decoded_bytes >= long_tone.size() - 44, "the decoded one holds all of it");
        decoded_audio.Play(decoded);
        streamed_audio.Play(streamed);
        part_audio.Play(part);
        const std::vector<float> a = Mix(decoded_audio, 1.0f);
        const std::vector<float> b = Mix(streamed_audio, 1.0f);
        const std::vector<float> c = Mix(part_audio, 1.0f);
        Expect(a == b && a == c, "streamed, from a part of a file or not, it is the decoded sound sample for sample");
        Expect(Loudness(a) > 0.2, "and it is heard");
        const std::uint64_t read = streamed_audio.GetStats().streamed_bytes_read;
        std::printf("  after 1 s of a 60 s sound: %llu of %zu bytes read\n", static_cast<unsigned long long>(read), long_tone.size());
        Expect(read > 0 && read < long_tone.size() / 10, "after 1 s it has read a little of the file, not all of it");
        Expect(streamed_audio.GetStats().decoded_bytes == 0, "nothing of it is decoded in memory");
    }

    // A short streamed sound loops, and two voices of one play at once.
    {
        const std::filesystem::path short_path = folder / "short_tone.wav";
        WriteBytes(short_path, MakeToneWave(0.5f, 440.0));
        poligon::AudioSystem audio(IntoMemory());
        const poligon::SoundHandle sound = audio.LoadStreamedSound(short_path.string().c_str(), error);
        poligon::PlaySettings looped;
        looped.loop = true;
        const poligon::VoiceHandle voice = audio.Play(sound, looped);
        const double first = Loudness(Mix(audio, 0.4f));
        Mix(audio, 0.4f);
        audio.Update(0.8f);
        Expect(audio.IsPlaying(voice) && std::fabs(Loudness(Mix(audio, 0.2f)) - first) < 0.01, "a streamed sound loops past its end");
        audio.Stop(voice);
        audio.Play(sound);
        audio.Play(sound);
        Expect(std::fabs(Loudness(Mix(audio, 0.2f)) - 2.0 * first) < 0.01, "two voices of one streamed sound play at once");
        // Another sample rate than the mixer's, looping, at another pitch: resampled twice.
        const std::filesystem::path slow_path = folder / "slow_tone.wav";
        WriteBytes(slow_path, MakeToneWave(0.5f, 440.0, 22050));
        const poligon::SoundHandle slow = audio.LoadStreamedSound(slow_path.string().c_str(), error);
        poligon::PlaySettings slow_settings;
        slow_settings.loop = true;
        slow_settings.pitch = 1.5f;
        const poligon::VoiceHandle slow_voice = audio.Play(slow, slow_settings);
        Expect(Loudness(Mix(audio, 2.0f)) > 0.2 && audio.IsPlaying(slow_voice), "a streamed sound of another rate loops at another pitch");
        audio.Stop(slow_voice);
        Expect(audio.LoadStreamedSound((folder / "none.wav").string().c_str(), error).id == 0 && error.find("none.wav") != std::string::npos,
               "a file that is not there is an error naming it");
        Expect(audio.LoadStreamedSound(packed_path.string().c_str(), 0, 500, error).id == 0, "a part that is no sound is an error");
    }

    // Groups and the master volume.
    {
        poligon::AudioSystem audio(IntoMemory());
        const std::vector<std::uint8_t> tone = MakeToneWave(4.0f, 440.0);
        const poligon::SoundHandle sound = audio.LoadSoundFromMemory(tone.data(), tone.size(), error);
        poligon::PlaySettings music;
        music.group = poligon::SoundGroup::Music;
        const poligon::VoiceHandle music_voice = audio.Play(sound, music);
        const double full = Loudness(Mix(audio, 0.2f));
        audio.SetGroupVolume(poligon::SoundGroup::Music, 0.5f);
        Expect(std::fabs(Loudness(Mix(audio, 0.2f)) - 0.5 * full) < 1e-3, "the music group at 0.5 halves the music");
        audio.SetMasterVolume(0.5f);
        Expect(std::fabs(Loudness(Mix(audio, 0.2f)) - 0.25 * full) < 1e-3 && audio.GetMasterVolume() == 0.5f, "and the master at 0.5 halves it again");
        audio.SetMasterVolume(1.0f);
        audio.SetGroupVolume(poligon::SoundGroup::Music, 0.0f);
        const poligon::VoiceHandle effect = audio.Play(sound);  // Effects
        Expect(std::fabs(Loudness(Mix(audio, 0.2f)) - full) < 1e-3, "another group stays as it was");
        audio.Stop(effect);
        audio.SetGroupVolume(poligon::SoundGroup::Music, 1.0f);
        audio.SetGroupPaused(poligon::SoundGroup::Music, true);
        Expect(Loudness(Mix(audio, 0.2f)) < 1e-6 && audio.IsPlaying(music_voice) && audio.IsGroupPaused(poligon::SoundGroup::Music),
               "a paused group is silent, and its voices are there");
        audio.Update(1.0f);
        Expect(audio.IsPlaying(music_voice), "Update does not forget a paused voice");
        poligon::PlaySettings far_music = music;
        far_music.positional = true;
        far_music.position = glm::dvec3(0.0, 0.0, -34.3);
        far_music.delay_by_distance = true;  // 0.1 s
        const poligon::VoiceHandle delayed = audio.Play(sound, far_music);
        audio.Update(0.5f);
        audio.SetGroupPaused(poligon::SoundGroup::Music, false);
        Expect(std::fabs(Loudness(Mix(audio, 0.2f)) - full) < 1e-3, "it goes on");
        audio.Update(0.05f);
        Expect(audio.IsPlaying(delayed) && std::fabs(Loudness(Mix(audio, 0.2f)) - full) < 1e-3, "a delayed voice waited while its group was paused");
        audio.Update(0.1f);
        Expect(Loudness(Mix(audio, 0.2f)) > full * 1.01, "and starts when its delay has passed after that");
        Expect(poligon::FindSoundGroup("Ambience") == poligon::SoundGroup::Ambience && std::string(poligon::GetSoundGroupName(poligon::SoundGroup::Interface)) == "Interface",
               "groups by name");
    }

    // Pitch and fading in.
    {
        poligon::AudioSystem audio(IntoMemory());
        const std::vector<std::uint8_t> tone = MakeToneWave(8.0f, 440.0);
        const poligon::SoundHandle sound = audio.LoadSoundFromMemory(tone.data(), tone.size(), error);
        poligon::PlaySettings higher;
        higher.pitch = 2.0f;
        const poligon::VoiceHandle voice = audio.Play(sound, higher);
        const double doubled = Frequency(Mix(audio, 1.0f));
        audio.SetVoicePitch(voice, 0.5f);
        Mix(audio, 0.05f);
        const double halved = Frequency(Mix(audio, 1.0f));
        std::printf("  pitch 2: %.1f Hz, pitch 0.5: %.1f Hz\n", doubled, halved);
        Expect(std::fabs(doubled - 880.0) < 3.0, "pitch 2 plays the 440 Hz tone at 880 Hz");
        Expect(std::fabs(halved - 220.0) < 3.0, "changed while it plays to 0.5: 220 Hz");
        audio.Stop(voice);
        audio.Update(0.0f);
        poligon::PlaySettings fading;
        fading.fade_in_seconds = 1.0f;
        audio.Play(sound, fading);
        const double start = Loudness(Mix(audio, 0.1f));
        Mix(audio, 0.8f);
        const double later = Loudness(Mix(audio, 0.1f));
        Expect(start < later * 0.2 && later > 0.2, "a fade-in rises from silence");
    }

    // Cooked, packed, and streamed out of the archive.
    {
        WriteBytes(folder / "source" / "theme.wav", MakeToneWave(3.0f, 440.0));
        {
            std::ofstream list(folder / "assets.txt");
            list << "poligon-assets 1\nsound music/theme\nsource theme.wav\n";
        }
        poligon::AssetList list;
        const bool listed = poligon::LoadAssetList((folder / "assets.txt").string().c_str(), list, error);
        const poligon::CookReport report = listed ? poligon::CookAssets(list, (folder / "assets.txt").string().c_str(), (folder / "source").string().c_str(),
                                                                        (folder / "cooked").string().c_str())
                                                  : poligon::CookReport{};
        const std::filesystem::path archive = folder / "sounds.pak";
        const bool packed_ok = listed && report.errors.empty() && poligon::PackAssets((folder / "cooked").string().c_str(), archive.string().c_str(), error);
        Expect(packed_ok, "a sound is cooked and packed");
        poligon::AssetLibrary library;
        std::string path;
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
        const bool found = packed_ok && library.Open(archive.string().c_str(), error) && library.FindFileOnDisk("music/theme.wav", path, offset, size);
        Expect(found && path == archive.string() && offset > 0 && size > 3u * kRate * 2u, "the archive says where it lies in it");
        Expect(!library.FindFileOnDisk("music/none.wav", path, offset, size), "a file it has not is not found");
        poligon::AudioSystem audio(IntoMemory());
        const poligon::SoundHandle sound = found ? audio.LoadStreamedSound(path.c_str(), offset, size, error) : poligon::SoundHandle{};
        Expect(sound.id != 0 && std::fabs(audio.GetSoundDuration(sound) - 3.0f) < 0.01f, "it is streamed out of the archive");
        if (sound.id != 0) {
            audio.Play(sound);
            Expect(Loudness(Mix(audio, 0.5f)) > 0.2, "and heard");
        }
        poligon::AssetLibrary folder_library;
        Expect(folder_library.Open((folder / "cooked").string().c_str(), error) && folder_library.FindFileOnDisk("music/theme.wav", path, offset, size) &&
                   offset == 0 && std::filesystem::path(path) == folder / "cooked" / "music" / "theme.wav",
               "in a cooked folder it is a file of its own");
    }
    return test::ExitCode();
}

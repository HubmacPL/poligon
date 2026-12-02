#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "poligon/core/math.h"

namespace poligon {

// Sound: sounds loaded from WAV or OGG files, played plainly or from a place in the world
// (quieter with distance, from the listener's side, late by the time sound takes to travel),
// and a listener at the camera. The mixing is done by the SDL3_mixer library; this header is all
// of it that shows.
//
// Sound is not part of a game's state: it is not in the state hash, and a replay sounds as the
// game's calls make it sound. Call it from the game like drawing: Play when something happens,
// SetListener and Update once per tick (or frame) with game time.
//
// Units: meters and seconds; world positions in double, as everywhere.

// Identifies a loaded sound. An id of 0 is never valid.
struct SoundHandle {
    std::uint32_t id = 0;
};

// Identifies one playing of a sound. An id of 0 is never valid; ids are not given out again.
struct VoiceHandle {
    std::uint32_t id = 0;
};

// Groups of sounds with a volume of their own, under the master volume: what a game's sound settings change.
// Every voice is in one (PlaySettings::group); a group can also be paused (a pause menu stops the world's
// sounds and keeps its own).
enum class SoundGroup { Effects, Music, Ambience, Interface, Count };

const char* GetSoundGroupName(SoundGroup group);   // "Effects", "Music", "Ambience", "Interface" (as levels write it)
SoundGroup FindSoundGroup(const std::string& name);  // Count for a name that is none

struct AudioConfig {
    // true: play through the default output device. false, or when there is no device (a
    // computer without a sound card, a test machine): mix into memory only, where Generate
    // reads it; everything else works the same.
    bool use_device = true;
    int sample_rate = 48000;
};

// How a sound plays (AudioSystem::Play).
struct PlaySettings {
    float volume = 1.0f;
    bool loop = false;
    // A sound in the world: heard from `position` relative to the listener (left, right, behind),
    // at full volume up to reference_distance, then volume * reference_distance / distance
    // (OpenAL's inverse distance, clamped), and not at all beyond max_distance. false: plain
    // stereo at `volume` (music, the player's own steps, a menu).
    bool positional = false;
    glm::dvec3 position{0.0};
    float reference_distance = 1.0f;
    float max_distance = 800.0f;
    // Starts as late as sound takes to come from `position` to the listener when Play is called
    // (kSpeedOfSound): a far shot or thunder heard after it is seen. Counted in Update's time.
    bool delay_by_distance = false;
    SoundGroup group = SoundGroup::Effects;
    // How fast it plays: 2 is an octave higher and twice as fast, 0.5 an octave lower and half as fast (the
    // sound is resampled, so height and speed go together). From 0.01 to 100. SetVoicePitch changes it while it
    // plays, smoothly: a glider's variometer, an engine's revolutions.
    float pitch = 1.0f;
    // Rises from silence over this many seconds when it starts.
    float fade_in_seconds = 0.0f;
};

// What the audio holds and does now (AudioSystem::GetStats).
struct AudioStats {
    int voices = 0;                          // playing, paused or waiting for their distance delay
    std::uint64_t decoded_bytes = 0;         // sounds loaded with LoadSound, decoded in memory
    std::uint64_t streamed_bytes_read = 0;   // read from the files of streamed sounds since the start
};

// Meters per second in air at about 20 degrees C.
inline constexpr float kSpeedOfSound = 343.0f;

class AudioSystem {
public:
    explicit AudioSystem(const AudioConfig& config = AudioConfig{});
    ~AudioSystem();
    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    // Whether sound goes to an output device (see AudioConfig::use_device).
    bool HasDevice() const;
    int GetSampleRate() const;

    // A WAV or OGG file, decoded into memory at once. An invalid handle and `error` when it
    // cannot be read. From the asset list's "sound" assets: AssetLibrary::ReadFile, then
    // LoadSoundFromMemory with the bytes.
    SoundHandle LoadSound(const char* path, std::string& error);
    SoundHandle LoadSoundFromMemory(const void* data, std::size_t size, std::string& error);
    // A long sound (music, ambience, a recording of many minutes): nothing of it is decoded or kept at load,
    // only checked; every voice that plays it reads the file a little ahead of where it is and decodes as it
    // goes, so it costs a few kilobytes and not tens of megabytes. A file of its own, or a part of a file
    // (`offset`, `size`): a cooked sound in an archive, as AssetLibrary::FindFileOnDisk tells where. The file
    // must stay there while the sound is loaded.
    SoundHandle LoadStreamedSound(const char* path, std::string& error);
    SoundHandle LoadStreamedSound(const char* path, std::uint64_t offset, std::uint64_t size, std::string& error);
    bool IsStreamed(SoundHandle sound) const;
    // Seconds the sound lasts.
    float GetSoundDuration(SoundHandle sound) const;

    // Starts a sound (a sound may play many times at once). The voice ends by itself when the
    // sound ends, unless it loops.
    VoiceHandle Play(SoundHandle sound, const PlaySettings& settings = PlaySettings{});
    // Stops a voice, fading out over `fade_seconds`; a voice that has ended may be given.
    void Stop(VoiceHandle voice, float fade_seconds = 0.0f);
    // True while the voice plays or waits for its distance delay.
    bool IsPlaying(VoiceHandle voice) const;
    void SetVoicePosition(VoiceHandle voice, const glm::dvec3& position);
    void SetVoiceVolume(VoiceHandle voice, float volume);
    // See PlaySettings::pitch.
    void SetVoicePitch(VoiceHandle voice, float pitch);

    // Where the listener is and which way it faces (usually the camera).
    void SetListener(const glm::dvec3& position, const glm::vec3& forward, const glm::vec3& up = glm::vec3(0.0f, 1.0f, 0.0f));
    // Multiplies every sound.
    void SetMasterVolume(float volume);
    float GetMasterVolume() const;
    // Multiplies the sounds of one group (1 by default), under the master volume.
    void SetGroupVolume(SoundGroup group, float volume);
    float GetGroupVolume(SoundGroup group) const;
    // A paused group's voices stand where they are (delays too) until it goes on.
    void SetGroupPaused(SoundGroup group, bool paused);
    bool IsGroupPaused(SoundGroup group) const;

    AudioStats GetStats() const;

    // Moves the audio's game time on: starts voices whose distance delay has passed, places
    // voices where they are relative to the listener, and forgets voices that have ended.
    void Update(float delta_seconds);

    // Without a device: mixes the next `frames` sample frames into `stereo` (two floats each,
    // left then right). With a device the device takes the sound; this then writes silence.
    void Generate(float* stereo, int frames);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace poligon

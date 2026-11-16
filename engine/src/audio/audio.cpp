#include "poligon/audio/audio.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include <SDL3/SDL.h>
#include <SDL3_mixer/SDL_mixer.h>

#include "poligon/core/fatal_error.h"

namespace poligon {

namespace {

// SDL_mixer is set up with the first AudioSystem and taken down with the last.
int g_system_count = 0;

} // namespace

struct AudioSystem::Impl {
    struct Voice {
        MIX_Track* track = nullptr;
        PlaySettings settings;
        float delay_left = 0.0f;  // seconds before it starts (distance delay)
        bool started = false;
        bool done = false;
    };

    AudioConfig config;
    bool device = false;
    bool audio_subsystem = false;
    MIX_Mixer* mixer = nullptr;
    std::vector<MIX_Audio*> sounds;  // by handle id - 1
    std::vector<Voice> voices;       // by handle id - 1; ended voices keep their place, without a track
    glm::dvec3 listener{0.0};
    glm::vec3 forward{0.0f, 0.0f, -1.0f};
    glm::vec3 up{0.0f, 1.0f, 0.0f};

    MIX_Audio* GetSound(SoundHandle handle, const char* caller) const {
        if (handle.id == 0 || handle.id > sounds.size() || sounds[handle.id - 1] == nullptr) {
            FatalError((std::string("AudioSystem::") + caller + ": invalid sound handle").c_str());
        }
        return sounds[handle.id - 1];
    }

    Voice* FindVoice(VoiceHandle handle, const char* caller) {
        if (handle.id == 0 || handle.id > voices.size()) {
            FatalError((std::string("AudioSystem::") + caller + ": invalid voice handle").c_str());
        }
        Voice& voice = voices[handle.id - 1];
        return voice.done ? nullptr : &voice;
    }

    float Distance(const Voice& voice) const {
        return static_cast<float>(glm::length(voice.settings.position - listener));
    }

    // A positional voice's volume by distance, and where it is relative to the listener for the
    // mixer's panning: a direction no longer than 1, so that the mixer's own distance attenuation
    // (OpenAL's inverse distance from 1 unit) leaves it alone and ours decides.
    void Place(Voice& voice) const {
        if (voice.track == nullptr) {
            return;
        }
        float gain = voice.settings.volume;
        if (voice.settings.positional) {
            const glm::vec3 offset(voice.settings.position - listener);
            const float distance = glm::length(offset);
            const float reference = std::max(voice.settings.reference_distance, 0.001f);
            gain *= distance > voice.settings.max_distance ? 0.0f : distance <= reference ? 1.0f : reference / distance;
            const glm::vec3 front = glm::normalize(forward);
            const glm::vec3 right = glm::normalize(glm::cross(front, up));
            const glm::vec3 above = glm::cross(right, front);
            // Listener space as OpenAL has it: x right, y up, z backwards.
            glm::vec3 local(glm::dot(offset, right), glm::dot(offset, above), -glm::dot(offset, front));
            const float length = glm::length(local);
            local = length > 1.0f ? local / length : length > 1e-4f ? local : glm::vec3(0.0f, 0.0f, -1e-3f);
            const MIX_Point3D point{local.x, local.y, local.z};
            MIX_SetTrack3DPosition(voice.track, &point);
        }
        MIX_SetTrackGain(voice.track, std::max(gain, 0.0f));
    }

    void Start(Voice& voice) {
        SDL_PropertiesID options = SDL_CreateProperties();
        SDL_SetNumberProperty(options, MIX_PROP_PLAY_LOOPS_NUMBER, voice.settings.loop ? -1 : 0);
        if (!MIX_PlayTrack(voice.track, options)) {
            voice.done = true;
        }
        SDL_DestroyProperties(options);
        voice.started = true;
    }

    void Finish(Voice& voice) {
        if (voice.track != nullptr) {
            MIX_DestroyTrack(voice.track);
            voice.track = nullptr;
        }
        voice.done = true;
    }
};

AudioSystem::AudioSystem(const AudioConfig& config) : impl_(std::make_unique<Impl>()) {
    Impl& impl = *impl_;
    impl.config = config;
    if (g_system_count++ == 0 && !MIX_Init()) {
        FatalError((std::string("AudioSystem: cannot set up SDL_mixer: ") + SDL_GetError()).c_str());
    }
    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_F32;
    spec.channels = 2;
    spec.freq = config.sample_rate > 0 ? config.sample_rate : 48000;
    if (config.use_device && SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        impl.audio_subsystem = true;
        impl.mixer = MIX_CreateMixerDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
        impl.device = impl.mixer != nullptr;
    }
    if (impl.mixer == nullptr) {
        // No device (none asked for, or none there): the same mixing, into memory.
        impl.mixer = MIX_CreateMixer(&spec);
        if (impl.mixer == nullptr) {
            FatalError((std::string("AudioSystem: cannot make a mixer: ") + SDL_GetError()).c_str());
        }
    }
    impl.config.sample_rate = spec.freq;
}

AudioSystem::~AudioSystem() {
    Impl& impl = *impl_;
    for (Impl::Voice& voice : impl.voices) {
        impl.Finish(voice);
    }
    for (MIX_Audio* sound : impl.sounds) {
        if (sound != nullptr) {
            MIX_DestroyAudio(sound);
        }
    }
    MIX_DestroyMixer(impl.mixer);
    if (impl.audio_subsystem) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
    if (--g_system_count == 0) {
        MIX_Quit();
    }
}

bool AudioSystem::HasDevice() const {
    return impl_->device;
}

int AudioSystem::GetSampleRate() const {
    return impl_->config.sample_rate;
}

SoundHandle AudioSystem::LoadSound(const char* path, std::string& error) {
    MIX_Audio* audio = MIX_LoadAudio(impl_->mixer, path, true);
    if (audio == nullptr) {
        error = std::string("cannot load sound ") + path + ": " + SDL_GetError();
        return SoundHandle{};
    }
    impl_->sounds.push_back(audio);
    return SoundHandle{static_cast<std::uint32_t>(impl_->sounds.size())};
}

SoundHandle AudioSystem::LoadSoundFromMemory(const void* data, std::size_t size, std::string& error) {
    SDL_IOStream* stream = data != nullptr && size > 0 ? SDL_IOFromConstMem(data, size) : nullptr;
    MIX_Audio* audio = stream != nullptr ? MIX_LoadAudio_IO(impl_->mixer, stream, true, true) : nullptr;
    if (audio == nullptr) {
        error = std::string("cannot load sound from memory: ") + (stream != nullptr ? SDL_GetError() : "no data");
        return SoundHandle{};
    }
    impl_->sounds.push_back(audio);
    return SoundHandle{static_cast<std::uint32_t>(impl_->sounds.size())};
}

float AudioSystem::GetSoundDuration(SoundHandle sound) const {
    MIX_Audio* audio = impl_->GetSound(sound, "GetSoundDuration");
    return static_cast<float>(MIX_AudioFramesToMS(audio, MIX_GetAudioDuration(audio))) / 1000.0f;
}

VoiceHandle AudioSystem::Play(SoundHandle sound, const PlaySettings& settings) {
    Impl& impl = *impl_;
    MIX_Audio* audio = impl.GetSound(sound, "Play");
    Impl::Voice voice;
    voice.settings = settings;
    voice.track = MIX_CreateTrack(impl.mixer);
    if (voice.track == nullptr || !MIX_SetTrackAudio(voice.track, audio)) {
        FatalError((std::string("AudioSystem::Play: cannot make a track: ") + SDL_GetError()).c_str());
    }
    if (settings.positional && settings.delay_by_distance) {
        voice.delay_left = impl.Distance(voice) / kSpeedOfSound;
    }
    impl.Place(voice);
    if (voice.delay_left <= 0.0f) {
        impl.Start(voice);
    }
    impl.voices.push_back(voice);
    return VoiceHandle{static_cast<std::uint32_t>(impl.voices.size())};
}

void AudioSystem::Stop(VoiceHandle voice, float fade_seconds) {
    Impl::Voice* found = impl_->FindVoice(voice, "Stop");
    if (found == nullptr) {
        return;
    }
    if (found->started && fade_seconds > 0.0f) {
        MIX_StopTrack(found->track, MIX_TrackMSToFrames(found->track, static_cast<Sint64>(fade_seconds * 1000.0f)));
        return;  // Update forgets it once the fade has ended
    }
    impl_->Finish(*found);
}

bool AudioSystem::IsPlaying(VoiceHandle voice) const {
    Impl::Voice* found = impl_->FindVoice(voice, "IsPlaying");
    return found != nullptr && (!found->started || MIX_TrackPlaying(found->track));
}

void AudioSystem::SetVoicePosition(VoiceHandle voice, const glm::dvec3& position) {
    if (Impl::Voice* found = impl_->FindVoice(voice, "SetVoicePosition")) {
        found->settings.position = position;
        impl_->Place(*found);
    }
}

void AudioSystem::SetVoiceVolume(VoiceHandle voice, float volume) {
    if (Impl::Voice* found = impl_->FindVoice(voice, "SetVoiceVolume")) {
        found->settings.volume = volume;
        impl_->Place(*found);
    }
}

void AudioSystem::SetListener(const glm::dvec3& position, const glm::vec3& forward, const glm::vec3& up) {
    Impl& impl = *impl_;
    if (glm::length(forward) < 1e-6f || glm::length(glm::cross(forward, up)) < 1e-6f) {
        FatalError("AudioSystem::SetListener: forward must not be zero nor along up");
    }
    impl.listener = position;
    impl.forward = forward;
    impl.up = up;
    for (Impl::Voice& voice : impl.voices) {
        if (!voice.done) {
            impl.Place(voice);
        }
    }
}

void AudioSystem::SetMasterVolume(float volume) {
    MIX_SetMixerGain(impl_->mixer, std::max(volume, 0.0f));
}

void AudioSystem::Update(float delta_seconds) {
    Impl& impl = *impl_;
    for (Impl::Voice& voice : impl.voices) {
        if (voice.done) {
            continue;
        }
        if (!voice.started) {
            voice.delay_left -= delta_seconds;
            if (voice.delay_left <= 0.0f) {
                impl.Place(voice);
                impl.Start(voice);
            }
            continue;
        }
        if (!MIX_TrackPlaying(voice.track)) {
            impl.Finish(voice);
        }
    }
}

void AudioSystem::Generate(float* stereo, int frames) {
    if (stereo == nullptr || frames <= 0) {
        return;
    }
    const int bytes = frames * 2 * static_cast<int>(sizeof(float));
    if (impl_->device) {
        std::memset(stereo, 0, static_cast<std::size_t>(bytes));
        return;
    }
    if (MIX_Generate(impl_->mixer, stereo, bytes) < 0) {
        std::memset(stereo, 0, static_cast<std::size_t>(bytes));
    }
}

} // namespace poligon

#include "poligon/audio/audio.h"

#include <algorithm>
#include <atomic>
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

const char* const kGroupNames[static_cast<int>(SoundGroup::Count)] = {"Effects", "Music", "Ambience", "Interface"};

// A part of a file as a stream SDL_mixer reads from while it plays: a sound in an archive, or a file of its
// own (the part is then all of it). Its reads are counted for AudioStats; the mixer reads on its own thread.
struct FilePart {
    SDL_IOStream* file = nullptr;
    Sint64 offset = 0;
    Sint64 size = 0;
    Sint64 position = 0;
    std::atomic<std::uint64_t>* bytes_read = nullptr;
};

Sint64 SDLCALL FilePartSize(void* userdata) {
    return static_cast<FilePart*>(userdata)->size;
}

Sint64 SDLCALL FilePartSeek(void* userdata, Sint64 offset, SDL_IOWhence whence) {
    FilePart& part = *static_cast<FilePart*>(userdata);
    const Sint64 base = whence == SDL_IO_SEEK_SET ? 0 : whence == SDL_IO_SEEK_CUR ? part.position : part.size;
    const Sint64 position = base + offset;
    if (position < 0) {
        SDL_SetError("seek before the start of the sound");
        return -1;
    }
    part.position = position;
    return position;
}

size_t SDLCALL FilePartRead(void* userdata, void* buffer, size_t size, SDL_IOStatus* status) {
    FilePart& part = *static_cast<FilePart*>(userdata);
    const Sint64 left = std::max<Sint64>(part.size - part.position, 0);
    const size_t wanted = std::min(size, static_cast<size_t>(left));
    if (wanted == 0) {
        *status = SDL_IO_STATUS_EOF;
        return 0;
    }
    if (SDL_SeekIO(part.file, part.offset + part.position, SDL_IO_SEEK_SET) < 0) {
        *status = SDL_IO_STATUS_ERROR;
        return 0;
    }
    const size_t read = SDL_ReadIO(part.file, buffer, wanted);
    part.position += static_cast<Sint64>(read);
    part.bytes_read->fetch_add(read, std::memory_order_relaxed);
    if (read < wanted) {
        *status = SDL_GetIOStatus(part.file);
    }
    return read;
}

bool SDLCALL FilePartClose(void* userdata) {
    FilePart* part = static_cast<FilePart*>(userdata);
    const bool closed = SDL_CloseIO(part->file);
    delete part;
    return closed;
}

// Opens a part of a file as a stream; nullptr (and SDL's error) when the file does not open.
SDL_IOStream* OpenFilePart(const std::string& path, std::uint64_t offset, std::uint64_t size, std::atomic<std::uint64_t>& bytes_read) {
    SDL_IOStream* file = SDL_IOFromFile(path.c_str(), "rb");
    if (file == nullptr) {
        return nullptr;
    }
    auto* part = new FilePart;
    part->file = file;
    part->offset = static_cast<Sint64>(offset);
    part->size = static_cast<Sint64>(size);
    part->bytes_read = &bytes_read;
    SDL_IOStreamInterface functions;
    SDL_INIT_INTERFACE(&functions);
    functions.size = FilePartSize;
    functions.seek = FilePartSeek;
    functions.read = FilePartRead;
    functions.close = FilePartClose;
    SDL_IOStream* stream = SDL_OpenIO(&functions, part);
    if (stream == nullptr) {
        SDL_CloseIO(file);
        delete part;
    }
    return stream;
}

} // namespace

const char* GetSoundGroupName(SoundGroup group) {
    return group < SoundGroup::Count ? kGroupNames[static_cast<int>(group)] : "";
}

SoundGroup FindSoundGroup(const std::string& name) {
    for (int i = 0; i < static_cast<int>(SoundGroup::Count); ++i) {
        if (name == kGroupNames[i]) {
            return static_cast<SoundGroup>(i);
        }
    }
    return SoundGroup::Count;
}

struct AudioSystem::Impl {
    struct Sound {
        MIX_Audio* audio = nullptr;  // decoded; nullptr for a streamed sound
        bool streamed = false;
        std::string path;
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
        float duration = 0.0f;
        std::uint64_t decoded_bytes = 0;
    };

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
    std::vector<Sound> sounds;  // by handle id - 1
    std::vector<Voice> voices;  // by handle id - 1; ended voices keep their place, without a track
    glm::dvec3 listener{0.0};
    glm::vec3 forward{0.0f, 0.0f, -1.0f};
    glm::vec3 up{0.0f, 1.0f, 0.0f};
    float master_volume = 1.0f;
    float group_volumes[static_cast<int>(SoundGroup::Count)] = {1.0f, 1.0f, 1.0f, 1.0f};
    bool group_paused[static_cast<int>(SoundGroup::Count)] = {};
    std::atomic<std::uint64_t> streamed_bytes_read{0};

    const Sound& GetSound(SoundHandle handle, const char* caller) const {
        if (handle.id == 0 || handle.id > sounds.size()) {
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

    static int GroupIndex(SoundGroup group, const char* caller) {
        if (group >= SoundGroup::Count) {
            FatalError((std::string("AudioSystem::") + caller + ": invalid sound group").c_str());
        }
        return static_cast<int>(group);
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
        float gain = voice.settings.volume * group_volumes[static_cast<int>(voice.settings.group)];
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
        if (voice.settings.fade_in_seconds > 0.0f) {
            SDL_SetNumberProperty(options, MIX_PROP_PLAY_FADE_IN_MILLISECONDS_NUMBER, static_cast<Sint64>(voice.settings.fade_in_seconds * 1000.0f));
        }
        if (!MIX_PlayTrack(voice.track, options)) {
            Finish(voice);
        } else if (group_paused[static_cast<int>(voice.settings.group)]) {
            MIX_PauseTrack(voice.track);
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

    SoundHandle AddDecoded(MIX_Audio* audio) {
        Sound sound;
        sound.audio = audio;
        SDL_AudioSpec spec{};
        const Sint64 frames = MIX_GetAudioDuration(audio);
        if (MIX_GetAudioFormat(audio, &spec) && frames > 0) {
            sound.decoded_bytes = static_cast<std::uint64_t>(frames) * static_cast<std::uint64_t>(spec.channels) * SDL_AUDIO_BYTESIZE(spec.format);
        }
        sound.duration = static_cast<float>(MIX_AudioFramesToMS(audio, frames)) / 1000.0f;
        sounds.push_back(sound);
        return SoundHandle{static_cast<std::uint32_t>(sounds.size())};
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
    for (Impl::Sound& sound : impl.sounds) {
        if (sound.audio != nullptr) {
            MIX_DestroyAudio(sound.audio);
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
    return impl_->AddDecoded(audio);
}

SoundHandle AudioSystem::LoadSoundFromMemory(const void* data, std::size_t size, std::string& error) {
    SDL_IOStream* stream = data != nullptr && size > 0 ? SDL_IOFromConstMem(data, size) : nullptr;
    MIX_Audio* audio = stream != nullptr ? MIX_LoadAudio_IO(impl_->mixer, stream, true, true) : nullptr;
    if (audio == nullptr) {
        error = std::string("cannot load sound from memory: ") + (stream != nullptr ? SDL_GetError() : "no data");
        return SoundHandle{};
    }
    return impl_->AddDecoded(audio);
}

SoundHandle AudioSystem::LoadStreamedSound(const char* path, std::string& error) {
    SDL_IOStream* file = SDL_IOFromFile(path, "rb");
    const Sint64 size = file != nullptr ? SDL_GetIOSize(file) : -1;
    if (file != nullptr) {
        SDL_CloseIO(file);
    }
    if (size <= 0) {
        error = std::string("cannot load sound ") + path + ": " + (size == 0 ? "the file is empty" : SDL_GetError());
        return SoundHandle{};
    }
    return LoadStreamedSound(path, 0, static_cast<std::uint64_t>(size), error);
}

SoundHandle AudioSystem::LoadStreamedSound(const char* path, std::uint64_t offset, std::uint64_t size, std::string& error) {
    Impl& impl = *impl_;
    std::atomic<std::uint64_t> checking{0};
    SDL_IOStream* stream = OpenFilePart(path, offset, size, checking);
    // Only its beginning is read: which kind of sound it is, its format and how long it lasts.
    MIX_AudioDecoder* decoder = stream != nullptr ? MIX_CreateAudioDecoder_IO(stream, true, 0) : nullptr;
    if (decoder == nullptr) {
        error = std::string("cannot load sound ") + path + ": " + SDL_GetError();
        return SoundHandle{};
    }
    Impl::Sound sound;
    sound.streamed = true;
    sound.path = path;
    sound.offset = offset;
    sound.size = size;
    SDL_AudioSpec spec{};
    const Sint64 frames = SDL_GetNumberProperty(MIX_GetAudioDecoderProperties(decoder), MIX_PROP_METADATA_DURATION_FRAMES_NUMBER, -1);
    if (MIX_GetAudioDecoderFormat(decoder, &spec) && frames > 0 && spec.freq > 0) {
        sound.duration = static_cast<float>(static_cast<double>(frames) / spec.freq);
    }
    MIX_DestroyAudioDecoder(decoder);
    impl.sounds.push_back(sound);
    return SoundHandle{static_cast<std::uint32_t>(impl.sounds.size())};
}

bool AudioSystem::IsStreamed(SoundHandle sound) const {
    return impl_->GetSound(sound, "IsStreamed").streamed;
}

float AudioSystem::GetSoundDuration(SoundHandle sound) const {
    return impl_->GetSound(sound, "GetSoundDuration").duration;
}

VoiceHandle AudioSystem::Play(SoundHandle sound, const PlaySettings& settings) {
    Impl& impl = *impl_;
    const Impl::Sound& found = impl.GetSound(sound, "Play");
    Impl::GroupIndex(settings.group, "Play");
    if (!(settings.pitch >= 0.01f && settings.pitch <= 100.0f)) {
        FatalError("AudioSystem::Play: pitch must be from 0.01 to 100");
    }
    Impl::Voice voice;
    voice.settings = settings;
    voice.track = MIX_CreateTrack(impl.mixer);
    if (voice.track == nullptr) {
        FatalError((std::string("AudioSystem::Play: cannot make a track: ") + SDL_GetError()).c_str());
    }
    if (found.streamed) {
        // Every voice reads the file by itself, from where it is.
        SDL_IOStream* stream = OpenFilePart(found.path, found.offset, found.size, impl.streamed_bytes_read);
        if (stream == nullptr || !MIX_SetTrackIOStream(voice.track, stream, true)) {
            if (stream != nullptr) {
                SDL_CloseIO(stream);
            }
            SDL_Log("AudioSystem::Play: cannot read %s: %s", found.path.c_str(), SDL_GetError());
            impl.Finish(voice);
            impl.voices.push_back(voice);
            return VoiceHandle{static_cast<std::uint32_t>(impl.voices.size())};
        }
    } else if (!MIX_SetTrackAudio(voice.track, found.audio)) {
        FatalError((std::string("AudioSystem::Play: cannot give a track its sound: ") + SDL_GetError()).c_str());
    }
    MIX_SetTrackFrequencyRatio(voice.track, settings.pitch);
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
    if (found->started && fade_seconds > 0.0f && !MIX_TrackPaused(found->track)) {
        MIX_StopTrack(found->track, MIX_TrackMSToFrames(found->track, static_cast<Sint64>(fade_seconds * 1000.0f)));
        return;  // Update forgets it once the fade has ended
    }
    impl_->Finish(*found);
}

bool AudioSystem::IsPlaying(VoiceHandle voice) const {
    Impl::Voice* found = impl_->FindVoice(voice, "IsPlaying");
    return found != nullptr && (!found->started || MIX_TrackPlaying(found->track) || MIX_TrackPaused(found->track));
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

void AudioSystem::SetVoicePitch(VoiceHandle voice, float pitch) {
    if (!(pitch >= 0.01f && pitch <= 100.0f)) {
        FatalError("AudioSystem::SetVoicePitch: pitch must be from 0.01 to 100");
    }
    if (Impl::Voice* found = impl_->FindVoice(voice, "SetVoicePitch")) {
        found->settings.pitch = pitch;
        MIX_SetTrackFrequencyRatio(found->track, pitch);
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
    impl_->master_volume = std::max(volume, 0.0f);
    MIX_SetMixerGain(impl_->mixer, impl_->master_volume);
}

float AudioSystem::GetMasterVolume() const {
    return impl_->master_volume;
}

void AudioSystem::SetGroupVolume(SoundGroup group, float volume) {
    Impl& impl = *impl_;
    impl.group_volumes[Impl::GroupIndex(group, "SetGroupVolume")] = std::max(volume, 0.0f);
    for (Impl::Voice& voice : impl.voices) {
        if (!voice.done && voice.settings.group == group) {
            impl.Place(voice);
        }
    }
}

float AudioSystem::GetGroupVolume(SoundGroup group) const {
    return impl_->group_volumes[Impl::GroupIndex(group, "GetGroupVolume")];
}

void AudioSystem::SetGroupPaused(SoundGroup group, bool paused) {
    Impl& impl = *impl_;
    bool& was = impl.group_paused[Impl::GroupIndex(group, "SetGroupPaused")];
    if (was == paused) {
        return;
    }
    was = paused;
    for (Impl::Voice& voice : impl.voices) {
        if (!voice.done && voice.started && voice.settings.group == group) {
            if (paused) {
                MIX_PauseTrack(voice.track);
            } else {
                MIX_ResumeTrack(voice.track);
            }
        }
    }
}

bool AudioSystem::IsGroupPaused(SoundGroup group) const {
    return impl_->group_paused[Impl::GroupIndex(group, "IsGroupPaused")];
}

AudioStats AudioSystem::GetStats() const {
    AudioStats stats;
    for (const Impl::Voice& voice : impl_->voices) {
        stats.voices += voice.done ? 0 : 1;
    }
    for (const Impl::Sound& sound : impl_->sounds) {
        stats.decoded_bytes += sound.decoded_bytes;
    }
    stats.streamed_bytes_read = impl_->streamed_bytes_read.load(std::memory_order_relaxed);
    return stats;
}

void AudioSystem::Update(float delta_seconds) {
    Impl& impl = *impl_;
    for (Impl::Voice& voice : impl.voices) {
        if (voice.done) {
            continue;
        }
        if (!voice.started) {
            if (impl.group_paused[static_cast<int>(voice.settings.group)]) {
                continue;
            }
            voice.delay_left -= delta_seconds;
            if (voice.delay_left <= 0.0f) {
                impl.Place(voice);
                impl.Start(voice);
            }
            continue;
        }
        if (!MIX_TrackPlaying(voice.track) && !MIX_TrackPaused(voice.track)) {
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

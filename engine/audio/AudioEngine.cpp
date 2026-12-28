#include "engine/audio/AudioEngine.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <vector>

#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#include "engine/core/Log.hpp"
#include "engine/project/Project.hpp"

namespace velvet {

namespace {

constexpr float kPi = 3.14159265359f;

struct WorldEntityKey {
    const World* world = nullptr;
    entt::entity entity = entt::null;
    bool operator==(const WorldEntityKey&) const = default;
};

struct WorldEntityKeyHash {
    size_t operator()(const WorldEntityKey& k) const noexcept {
        size_t h1 = std::hash<const void*>{}(k.world);
        size_t h2 = std::hash<uint32_t>{}(static_cast<uint32_t>(k.entity));
        return h1 ^ (h2 * 2654435761u + 0x9e3779b9u + (h1 << 6) + (h1 >> 2));
    }
};

// -----------------------------------------------------------------------------
// Starter Procedural .wav Generator (so Phase 5A plays real 3D SFX immediately!)
// -----------------------------------------------------------------------------

void WriteMonoWav16(const std::filesystem::path& path, int sampleRate, const std::vector<float>& samples) {
    if (std::filesystem::exists(path)) return;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);

    std::ofstream out(path, std::ios::binary);
    if (!out) return;

    const uint16_t numChannels = 1;
    const uint16_t bitsPerSample = 16;
    const uint32_t byteRate = sampleRate * numChannels * (bitsPerSample / 8);
    const uint16_t blockAlign = numChannels * (bitsPerSample / 8);
    const uint32_t dataSize = static_cast<uint32_t>(samples.size() * sizeof(int16_t));
    const uint32_t chunkSize = 36 + dataSize;

    auto writeU32 = [&](uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
    auto writeU16 = [&](uint16_t v) { out.write(reinterpret_cast<const char*>(&v), 2); };

    out.write("RIFF", 4); writeU32(chunkSize);
    out.write("WAVE", 4);
    out.write("fmt ", 4); writeU32(16); writeU16(1); writeU16(numChannels);
    writeU32(static_cast<uint32_t>(sampleRate)); writeU32(byteRate);
    writeU16(blockAlign); writeU16(bitsPerSample);
    out.write("data", 4); writeU32(dataSize);

    for (float s : samples) {
        float clamped = std::clamp(s, -1.0f, 1.0f);
        int16_t pcm = static_cast<int16_t>(clamped * 32767.0f);
        out.write(reinterpret_cast<const char*>(&pcm), 2);
    }
}

} // namespace

void WriteStarterAudioFiles(const std::filesystem::path& projectRoot) {
    constexpr int kRate = 44100;
    uint32_t rng = 0xCAFEBABEu;
    auto whiteNoise = [&]() -> float {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<float>(rng & 0xFFFFu) / 32768.0f - 1.0f;
    };

    // 1. Anime Energy Sword Slash (fast whoosh + metallic harmonic shimmer)
    {
        std::vector<float> buf(static_cast<size_t>(kRate * 0.42f));
        float lp = 0.0f;
        for (size_t i = 0; i < buf.size(); ++i) {
            float t = static_cast<float>(i) / kRate;
            float u = t / 0.42f;
            float env = std::sin(std::min(u * 5.0f, 1.0f) * kPi * 0.5f) * std::exp(-u * 5.5f);
            float n = whiteNoise();
            lp += (n - lp) * (0.04f + 0.35f * (1.0f - u));
            float shimmer = std::sin(2.0f * kPi * (1400.0f - 950.0f * u) * t) * 0.28f
                          + std::sin(2.0f * kPi * (2350.0f - 1200.0f * u) * t) * 0.14f;
            buf[i] = (lp * 0.95f + shimmer) * env * 0.75f;
        }
        WriteMonoWav16(projectRoot / "assets/audio/anime_slash.wav", kRate, buf);
    }

    // 2. Impact Explosion (punchy sub-bass drop + filtered crackle)
    {
        std::vector<float> buf(static_cast<size_t>(kRate * 0.75f));
        float lp = 0.0f;
        float phase = 0.0f;
        for (size_t i = 0; i < buf.size(); ++i) {
            float t = static_cast<float>(i) / kRate;
            float u = t / 0.75f;
            float freq = 145.0f * std::exp(-u * 6.5f) + 34.0f;
            phase += 2.0f * kPi * freq / kRate;
            float sub = std::sin(phase) * std::exp(-u * 4.2f);
            float n = whiteNoise();
            lp += (n - lp) * (0.02f + 0.28f * std::exp(-u * 4.5f));
            float crack = lp * std::exp(-u * 3.8f) * 1.15f;
            buf[i] = std::tanh((sub * 0.9f + crack) * 1.3f) * 0.75f;
        }
        WriteMonoWav16(projectRoot / "assets/audio/impact_boom.wav", kRate, buf);
    }

    // 3. Seamless Looping 3D Crystal Aura Hum (ideal for testing 3D panning & distance fade!)
    {
        constexpr float kDur = 2.0f;
        std::vector<float> buf(static_cast<size_t>(kRate * kDur));
        for (size_t i = 0; i < buf.size(); ++i) {
            float t = static_cast<float>(i) / kRate;
            float mod = 0.75f + 0.25f * std::sin(2.0f * kPi * 1.5f * t);
            float s = std::sin(2.0f * kPi * 220.0f * t) * 0.30f
                    + std::sin(2.0f * kPi * 330.0f * t) * 0.20f
                    + std::sin(2.0f * kPi * 660.0f * t) * 0.08f * mod;
            buf[i] = s * 0.35f;
        }
        WriteMonoWav16(projectRoot / "assets/audio/aura_hum.wav", kRate, buf);
    }

    // 4. Clean UI Click
    {
        std::vector<float> buf(static_cast<size_t>(kRate * 0.06f));
        for (size_t i = 0; i < buf.size(); ++i) {
            float t = static_cast<float>(i) / kRate;
            float env = std::exp(-t * 90.0f);
            buf[i] = std::sin(2.0f * kPi * 1250.0f * t) * env * 0.55f;
        }
        WriteMonoWav16(projectRoot / "assets/audio/ui_click.wav", kRate, buf);
    }
}

namespace {

struct SoundVoice {
    std::unique_ptr<ma_sound> sound; // Heap-allocated for stable internal node pointers
    std::string loadedPath;
    std::string loadedGroup;

    ~SoundVoice() {
        if (sound) {
            ma_sound_uninit(sound.get());
        }
    }
};

struct OneShotVoice {
    std::unique_ptr<ma_sound> sound;
    const World* ownerWorld = nullptr;

    ~OneShotVoice() {
        if (sound) {
            ma_sound_uninit(sound.get());
        }
    }
};

} // namespace

struct AudioEngine::Impl {
    ma_engine      engine{};
    ma_sound_group grpBGM{};
    ma_sound_group grpSFX{};
    ma_sound_group grpVoice{};
    bool initialized = false;

    std::unordered_map<WorldEntityKey, std::unique_ptr<SoundVoice>, WorldEntityKeyHash> voices;
    std::vector<std::unique_ptr<OneShotVoice>> oneShots;

    ma_sound_group* ResolveGroup(const std::string& groupName) {
        if (groupName == "BGM")   return &grpBGM;
        if (groupName == "Voice") return &grpVoice;
        return &grpSFX;
    }

    SoundVoice* EnsureVoice(World& world, entt::entity e, const SoundComponent& sc) {
        if (!initialized || sc.audioPath.empty()) return nullptr;

        WorldEntityKey key{&world, e};
        auto& ptr = voices[key];
        const std::string resolvedPath = ResolveAssetPath(sc.audioPath, AssetKind::Audio);
        if (ptr && ptr->sound && ptr->loadedPath == resolvedPath && ptr->loadedGroup == sc.group) {
            return ptr.get();
        }

        // Release old voice if AudioPath or Group changed
        ptr.reset();

        auto voice = std::make_unique<SoundVoice>();
        voice->sound = std::make_unique<ma_sound>();
        ma_uint32 flags = (sc.group == "BGM") ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE;
        ma_sound_group* grp = ResolveGroup(sc.group);

        ma_result res = ma_sound_init_from_file(
            &engine, resolvedPath.c_str(), flags, grp, nullptr, voice->sound.get()
        );
        if (res != MA_SUCCESS) {
            Logger::Error("miniaudio failed to load '" + sc.audioPath + "' (resolved: '" + resolvedPath + "', code " + std::to_string(res) + ")");
            voice->sound.reset();
            return nullptr;
        }

        voice->loadedPath  = resolvedPath;
        voice->loadedGroup = sc.group;
        ApplySoundParams(world, e, sc, voice->sound.get());
        SoundVoice* raw = voice.get();
        ptr = std::move(voice);
        return raw;
    }

    void ApplySoundParams(World& world, entt::entity e, const SoundComponent& sc, ma_sound* s) const {
        if (!s) return;
        ma_sound_set_volume(s, std::max(0.0f, sc.volume));
        ma_sound_set_pitch(s, std::clamp(sc.pitch, 0.1f, 4.0f));
        ma_sound_set_looping(s, sc.looped ? MA_TRUE : MA_FALSE);
        ma_sound_set_spatialization_enabled(s, sc.spatial3D ? MA_TRUE : MA_FALSE);
        if (sc.spatial3D) {
            float minD = std::max(0.1f, sc.minDistance);
            float maxD = std::max(minD + 0.1f, sc.maxDistance);
            ma_sound_set_min_distance(s, minD);
            ma_sound_set_max_distance(s, maxD);
            ma_sound_set_attenuation_model(s, ma_attenuation_model_inverse);

            // Automatically tracks parent Part/MeshPart world position via hierarchy transform!
            glm::vec3 worldPos = glm::vec3(world.GetWorldMatrix(e)[3]);
            ma_sound_set_position(s, worldPos.x, worldPos.y, worldPos.z);
        }
    }
};

AudioEngine::AudioEngine() : m_impl(std::make_unique<Impl>()) {}
AudioEngine::~AudioEngine() { Shutdown(); }

bool AudioEngine::Init() {
    if (m_impl->initialized) return true;

    ma_result res = ma_engine_init(nullptr, &m_impl->engine);
    if (res != MA_SUCCESS) {
        Logger::Error("Failed to initialize miniaudio engine (code " + std::to_string(res) + ")");
        return false;
    }

    ma_sound_group_init(&m_impl->engine, 0, nullptr, &m_impl->grpBGM);
    ma_sound_group_init(&m_impl->engine, 0, nullptr, &m_impl->grpSFX);
    ma_sound_group_init(&m_impl->engine, 0, nullptr, &m_impl->grpVoice);

    m_impl->initialized = true;
    Logger::Info("miniaudio 3D AudioEngine initialized (Master / BGM / SFX / Voice groups ready).");
    return true;
}

void AudioEngine::Shutdown() {
    if (!m_impl || !m_impl->initialized) return;

    m_impl->oneShots.clear();
    m_impl->voices.clear();

    ma_sound_group_uninit(&m_impl->grpVoice);
    ma_sound_group_uninit(&m_impl->grpSFX);
    ma_sound_group_uninit(&m_impl->grpBGM);
    ma_engine_uninit(&m_impl->engine);
    m_impl->initialized = false;
}

bool AudioEngine::IsInitialized() const {
    return m_impl && m_impl->initialized;
}

void AudioEngine::SetListener(const glm::vec3& position, const glm::vec3& forward, const glm::vec3& up) {
    if (!m_impl->initialized) return;
    ma_engine_listener_set_position(&m_impl->engine, 0, position.x, position.y, position.z);
    ma_engine_listener_set_direction(&m_impl->engine, 0, forward.x, forward.y, forward.z);
    ma_engine_listener_set_world_up(&m_impl->engine, 0, up.x, up.y, up.z);
}

void AudioEngine::StartPlayOnStartSounds(World& world) {
    if (!m_impl->initialized) return;
    auto view = world.Registry().view<SoundComponent>();
    for (entt::entity e : view) {
        if (!world.IsDescendantOf(e, world.GetWorkspace()) && !world.IsDescendantOf(e, world.GetSoundService())) {
            continue;
        }
        auto& sc = view.get<SoundComponent>(e);
        if (sc.playOnStart && !sc.audioPath.empty()) {
            Play(world, e);
        }
    }
}

void AudioEngine::StopWorld(const World* world) {
    if (!m_impl->initialized) return;

    for (auto it = m_impl->voices.begin(); it != m_impl->voices.end(); ) {
        if (it->first.world == world) {
            if (it->second && it->second->sound) {
                ma_sound_stop(it->second->sound.get());
            }
            it = m_impl->voices.erase(it);
        } else {
            ++it;
        }
    }

    m_impl->oneShots.erase(
        std::remove_if(m_impl->oneShots.begin(), m_impl->oneShots.end(),
                       [&](const std::unique_ptr<OneShotVoice>& v) {
                           if (v->ownerWorld == world) {
                               if (v->sound) ma_sound_stop(v->sound.get());
                               return true;
                           }
                           return false;
                       }),
        m_impl->oneShots.end()
    );
}

void AudioEngine::Play(World& world, entt::entity entity) {
    if (!m_impl->initialized || !world.IsValid(entity)) return;
    auto* sc = world.Registry().try_get<SoundComponent>(entity);
    if (!sc || sc->audioPath.empty()) return;

    SoundVoice* voice = m_impl->EnsureVoice(world, entity, *sc);
    if (!voice || !voice->sound) return;

    m_impl->ApplySoundParams(world, entity, *sc, voice->sound.get());
    if (ma_sound_at_end(voice->sound.get())) {
        ma_sound_seek_to_pcm_frame(voice->sound.get(), 0);
    }
    ma_sound_start(voice->sound.get());
    sc->playing = true;
}

void AudioEngine::Pause(World& world, entt::entity entity) {
    if (!m_impl->initialized || !world.IsValid(entity)) return;
    if (auto* sc = world.Registry().try_get<SoundComponent>(entity)) sc->playing = false;

    auto it = m_impl->voices.find(WorldEntityKey{&world, entity});
    if (it != m_impl->voices.end() && it->second && it->second->sound) {
        ma_sound_stop(it->second->sound.get());
    }
}

void AudioEngine::Stop(World& world, entt::entity entity) {
    if (!m_impl->initialized || !world.IsValid(entity)) return;
    if (auto* sc = world.Registry().try_get<SoundComponent>(entity)) sc->playing = false;

    auto it = m_impl->voices.find(WorldEntityKey{&world, entity});
    if (it != m_impl->voices.end() && it->second && it->second->sound) {
        ma_sound_stop(it->second->sound.get());
        ma_sound_seek_to_pcm_frame(it->second->sound.get(), 0);
    }
}

bool AudioEngine::IsPlaying(const World& world, entt::entity entity) const {
    if (!m_impl->initialized) return false;
    auto it = m_impl->voices.find(WorldEntityKey{&world, entity});
    if (it != m_impl->voices.end() && it->second && it->second->sound) {
        return ma_sound_is_playing(it->second->sound.get()) == MA_TRUE;
    }
    return false;
}

void AudioEngine::PlayOneShot(
    const World* ownerWorld,
    const std::string& audioPath,
    float volume,
    float pitch,
    std::optional<glm::vec3> worldPosition
) {
    if (!m_impl->initialized || audioPath.empty()) return;

    const std::string resolvedPath = ResolveAssetPath(audioPath, AssetKind::Audio);
    auto voice = std::make_unique<OneShotVoice>();
    voice->ownerWorld = ownerWorld;
    voice->sound = std::make_unique<ma_sound>();

    ma_result res = ma_sound_init_from_file(
        &m_impl->engine, resolvedPath.c_str(), MA_SOUND_FLAG_DECODE, &m_impl->grpSFX, nullptr, voice->sound.get()
    );
    if (res != MA_SUCCESS) {
        Logger::Error("PlayOneShot failed to load '" + audioPath + "' (resolved: '" + resolvedPath + "', code " + std::to_string(res) + ")");
        voice->sound.reset();
        return;
    }

    ma_sound_set_volume(voice->sound.get(), std::max(0.0f, volume));
    ma_sound_set_pitch(voice->sound.get(), std::clamp(pitch, 0.1f, 4.0f));
    ma_sound_set_looping(voice->sound.get(), MA_FALSE);

    if (worldPosition.has_value()) {
        ma_sound_set_spatialization_enabled(voice->sound.get(), MA_TRUE);
        ma_sound_set_min_distance(voice->sound.get(), 2.5f);
        ma_sound_set_max_distance(voice->sound.get(), 65.0f);
        ma_sound_set_attenuation_model(voice->sound.get(), ma_attenuation_model_inverse);
        ma_sound_set_position(voice->sound.get(), worldPosition->x, worldPosition->y, worldPosition->z);
    } else {
        ma_sound_set_spatialization_enabled(voice->sound.get(), MA_FALSE);
    }

    ma_sound_start(voice->sound.get());
    m_impl->oneShots.push_back(std::move(voice));
}

void AudioEngine::Update(World& world) {
    if (!m_impl->initialized) return;

    // 1. Apply SoundService mixer group volumes live
    const SoundServiceComponent& ss = world.GetSoundServiceSettings();
    ma_engine_set_volume(&m_impl->engine, std::clamp(ss.masterVolume, 0.0f, 2.0f));
    ma_sound_group_set_volume(&m_impl->grpBGM,   std::clamp(ss.bgmVolume,   0.0f, 2.0f));
    ma_sound_group_set_volume(&m_impl->grpSFX,   std::clamp(ss.sfxVolume,   0.0f, 2.0f));
    ma_sound_group_set_volume(&m_impl->grpVoice, std::clamp(ss.voiceVolume, 0.0f, 2.0f));

    // 2. Prune voices whose entities were destroyed in `world`
    for (auto it = m_impl->voices.begin(); it != m_impl->voices.end(); ) {
        if (it->first.world == &world && !world.IsValid(it->first.entity)) {
            if (it->second && it->second->sound) ma_sound_stop(it->second->sound.get());
            it = m_impl->voices.erase(it);
        } else {
            ++it;
        }
    }

    // 3. Sync live volume, pitch, loop, and 3D parent world position for active Sound entities
    auto view = world.Registry().view<SoundComponent>();
    for (entt::entity e : view) {
        auto& sc = view.get<SoundComponent>(e);
        auto it = m_impl->voices.find(WorldEntityKey{&world, e});

        if (it != m_impl->voices.end() && it->second && it->second->sound) {
            const std::string resolvedNow = ResolveAssetPath(sc.audioPath, AssetKind::Audio);
            if (it->second->loadedPath != resolvedNow || it->second->loadedGroup != sc.group) {
                bool wasPlaying = sc.playing;
                if (wasPlaying) Play(world, e);
                else it->second.reset();
                continue;
            }
            ma_sound* s = it->second->sound.get();
            m_impl->ApplySoundParams(world, e, sc, s);

            bool playingNow = (ma_sound_is_playing(s) == MA_TRUE);
            if (!playingNow && ma_sound_at_end(s) == MA_TRUE) {
                sc.playing = false;
            }
        }
    }

    // 4. Prune finished fire-and-forget one-shots
    m_impl->oneShots.erase(
        std::remove_if(m_impl->oneShots.begin(), m_impl->oneShots.end(),
                       [](const std::unique_ptr<OneShotVoice>& v) {
                           return !v->sound || ma_sound_is_playing(v->sound.get()) == MA_FALSE;
                       }),
        m_impl->oneShots.end()
    );
}

} // namespace velvet
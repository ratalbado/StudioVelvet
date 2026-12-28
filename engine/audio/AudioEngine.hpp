#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include "engine/ecs/World.hpp"

namespace velvet {

// Generates the four small .wav files of the default scene in <projectRoot>/assets/audio, if missing.
void WriteStarterAudioFiles(const std::filesystem::path& projectRoot);

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    // Initializes miniaudio ma_engine + Master/BGM/SFX/Voice mixer groups.
    bool Init();
    void Shutdown();
    bool IsInitialized() const;

    // Syncs the 3D audio listener to the active camera every frame.
    void SetListener(const glm::vec3& position, const glm::vec3& forward, const glm::vec3& up);

    // Updates mixer group volumes, 3D Sound positions, and prunes finished one-shots.
    void Update(World& world);

    // Starts all Sound entities in `world` that have PlayOnStart == true (called on Play).
    void StartPlayOnStartSounds(World& world);

    // Stops & releases every active Sound instance and OneShot voice owned by `world`.
    void StopWorld(const World* world);

    // Per-Sound instance controls (used by Luau API & Studio Preview buttons)
    void Play(World& world, entt::entity entity);
    void Pause(World& world, entt::entity entity);
    void Stop(World& world, entt::entity entity);
    bool IsPlaying(const World& world, entt::entity entity) const;

    // Fire-and-forget SFX (SoundService:PlayOneShot) — 2D if position is std::nullopt, 3D if provided.
    void PlayOneShot(
        const World* ownerWorld,
        const std::string& audioPath,
        float volume = 1.0f,
        float pitch = 1.0f,
        std::optional<glm::vec3> worldPosition = std::nullopt
    );

    
private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace velvet
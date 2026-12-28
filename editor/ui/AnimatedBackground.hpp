#pragma once

// Pictures and animated GIFs behind the Studio panels. Files are read and shrunk on another thread,
// with a limit on memory, so even a huge GIF neither freezes Studio nor fills up a small PC.

#include <array>
#include <atomic>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include <imgui.h>

namespace velvet {

enum class FitMode { Cover, Stretch, Tile };

enum class BackgroundSlot { Studio, Hub, Explorer, Properties, ScriptEditor, Output, AssetBrowser, TeamCreate, Count };

struct BackgroundSettings {
    std::string path;            // Empty = none
    float opacity = 1.0f;
    float darken = 0.35f;        // How strongly `tint` covers it, so text stays readable
    ImVec4 tint{0.0f, 0.0f, 0.0f, 1.0f};
    FitMode fit = FitMode::Cover;
    float speed = 1.0f;          // 0.25 to 2
    int maxHeight = 720;         // Larger GIFs are shrunk to 720p or 1080p. Still pictures: always 1080p
    bool operator==(const BackgroundSettings& o) const {
        return path == o.path && opacity == o.opacity && darken == o.darken && fit == o.fit && speed == o.speed && maxHeight == o.maxHeight &&
               tint.x == o.tint.x && tint.y == o.tint.y && tint.z == o.tint.z && tint.w == o.tint.w;
    }
};

struct DecodedPicture {
    int width = 0, height = 0, sourceWidth = 0, sourceHeight = 0, sourceFrames = 0;
    std::vector<std::vector<uint8_t>> frames; // RGBA
    std::vector<float> seconds;               // How long each one shows
    std::string error;                        // Empty if it worked
    size_t Bytes() const { return frames.size() * static_cast<size_t>(width) * static_cast<size_t>(height) * 4; }
};

constexpr size_t kMaxPictureBytes = 128u * 1024u * 1024u;
DecodedPicture DecodePicture(const std::string& file, int maxHeight, size_t maxBytes = kMaxPictureBytes, const std::atomic<bool>* cancel = nullptr);

class AnimatedBackgrounds {
public:
    static constexpr size_t kSlots = static_cast<size_t>(BackgroundSlot::Count);
    static const char* Id(BackgroundSlot slot);    // In settings.json
    static const char* Label(BackgroundSlot slot); // On screen

    ~AnimatedBackgrounds();
    BackgroundSettings& Settings(BackgroundSlot slot) { return m_slots[static_cast<size_t>(slot)].settings; }
    const BackgroundSettings& Settings(BackgroundSlot slot) const { return m_slots[static_cast<size_t>(slot)].settings; }

    void Update(float dt, bool paused); // Once per frame, with the OpenGL context
    bool IsReady(BackgroundSlot slot) const { return m_slots[static_cast<size_t>(slot)].texture != 0; }
    bool Draw(ImDrawList* draw, BackgroundSlot slot, ImVec2 low, ImVec2 high, float rounding = 0.0f) const;
    std::string Status(BackgroundSlot slot) const; // "640 x 360, 48 frames, 42 MB"
    size_t Bytes() const;                          // Of all loaded pictures
    void Shutdown();                               // Before the OpenGL context goes away

private:
    struct Job {
        std::string path;
        int maxHeight = 720;
        std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>>(false);
        std::shared_future<std::shared_ptr<DecodedPicture>> result;
    };
    struct Slot {
        BackgroundSettings settings;
        std::shared_ptr<Job> job;                  // Shared by slots with the same file
        std::shared_ptr<DecodedPicture> picture;
        std::string shownPath;
        int shownHeight = 0;
        unsigned texture = 0;
        size_t frame = 0;
        float time = 0.0f;
    };
    std::array<Slot, kSlots> m_slots;
    std::vector<std::shared_ptr<Job>> m_old; // Cancelled, still finishing
};

} // namespace velvet

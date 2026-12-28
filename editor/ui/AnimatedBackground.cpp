#include "editor/ui/AnimatedBackground.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include <glad/gl.h>

#include "engine/core/Paths.hpp"

// Private copy: the engine's one does not offer reading a GIF frame by frame
#ifdef _MSC_VER
    #pragma warning(push, 0)
    #pragma warning(disable : 4505)
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_PSD
#define STBI_NO_PIC
#define STBI_NO_PNM
#include <stb_image.h>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace fs = std::filesystem;

namespace velvet {

namespace {

constexpr size_t kMaxFile = 256u * 1024u * 1024u;
constexpr int64_t kMaxPixels = 64'000'000;            // Of the original, per frame
constexpr int64_t kDecodeAtOnce = 96 * 1024 * 1024;   // Bytes of all GIF frames in full size

struct GifInfo { int width = 0, height = 0, frames = 0; };

// Counts the frames without decoding them
bool ReadGifInfo(const std::string& d, GifInfo& info) {
    auto at = [&](size_t i) { return i < d.size() ? static_cast<unsigned char>(d[i]) : 0u; };
    if (d.size() < 13 || (d.compare(0, 6, "GIF89a") != 0 && d.compare(0, 6, "GIF87a") != 0)) return false;
    info.width = static_cast<int>(at(6) | at(7) << 8);
    info.height = static_cast<int>(at(8) | at(9) << 8);
    size_t i = 13 + (at(10) & 0x80 ? 3u << ((at(10) & 7) + 1) : 0u);
    auto skipBlocks = [&] { while (i < d.size() && at(i) != 0) i += at(i) + 1; ++i; };
    while (i < d.size()) {
        const unsigned kind = at(i);
        if (kind == 0x21) { i += 2; skipBlocks(); }
        else if (kind == 0x2C) { ++info.frames; i += 10 + (at(i + 9) & 0x80 ? 3u << ((at(i + 9) & 7) + 1) : 0u) + 1; skipBlocks(); }
        else break; // 0x3B = the end, anything else is damage
    }
    return info.width > 0 && info.height > 0 && info.frames > 0;
}

// Averages the pixels each new one covers
std::vector<uint8_t> Shrink(const uint8_t* source, int w, int h, int newW, int newH) {
    std::vector<uint8_t> out(static_cast<size_t>(newW) * static_cast<size_t>(newH) * 4);
    if (newW == w && newH == h) { std::memcpy(out.data(), source, out.size()); return out; }
    for (int y = 0; y < newH; ++y) {
        const int y0 = static_cast<int>(static_cast<int64_t>(y) * h / newH), y1 = std::max(static_cast<int>(static_cast<int64_t>(y + 1) * h / newH), y0 + 1);
        for (int x = 0; x < newW; ++x) {
            const int x0 = static_cast<int>(static_cast<int64_t>(x) * w / newW), x1 = std::max(static_cast<int>(static_cast<int64_t>(x + 1) * w / newW), x0 + 1);
            uint64_t sum[4] = {};
            for (int sy = y0; sy < y1; ++sy) {
                const uint8_t* p = source + (static_cast<size_t>(sy) * static_cast<size_t>(w) + static_cast<size_t>(x0)) * 4;
                for (int sx = x0; sx < x1; ++sx, p += 4) for (int c = 0; c < 4; ++c) sum[c] += p[c];
            }
            const uint64_t count = static_cast<uint64_t>(x1 - x0) * static_cast<uint64_t>(y1 - y0);
            for (int c = 0; c < 4; ++c) out[(static_cast<size_t>(y) * static_cast<size_t>(newW) + static_cast<size_t>(x)) * 4 + static_cast<size_t>(c)] = static_cast<uint8_t>((sum[c] + count / 2) / count);
        }
    }
    return out;
}

float FrameSeconds(int milliseconds) { return milliseconds < 20 ? 0.1f : static_cast<float>(milliseconds) / 1000.0f; } // As browsers do

// Like stbi_load_gif_from_memory, but hands over one frame at a time instead of keeping them all
template <typename Fn>
void ForEachGifFrame(const std::string& bytes, Fn&& fn) {
    stbi__context s;
    stbi__start_mem(&s, reinterpret_cast<const stbi_uc*>(bytes.data()), static_cast<int>(bytes.size()));
    stbi__gif g;
    std::memset(&g, 0, sizeof(g));
    std::vector<stbi_uc> saved; // What a frame that is taken away again leaves behind
    int comp = 0;
    while (stbi_uc* pixels = stbi__gif_load_next(&s, &g, &comp, 4, saved.empty() ? nullptr : saved.data())) {
        if (pixels == reinterpret_cast<stbi_uc*>(&s)) break; // The end
        if ((g.eflags & 0x1c) != 0x0c) saved.assign(pixels, pixels + static_cast<size_t>(g.w) * static_cast<size_t>(g.h) * 4);
        if (!fn(pixels, g.delay)) break;
    }
    STBI_FREE(g.out);
}

} // namespace

DecodedPicture DecodePicture(const std::string& path, int maxHeight, size_t maxBytes, const std::atomic<bool>* cancel) {
    DecodedPicture out;
    std::error_code ec;
    const fs::path file = PathFromUtf8(path);
    if (!fs::is_regular_file(file, ec)) { out.error = "File not found"; return out; }
    if (fs::file_size(file, ec) > kMaxFile) { out.error = "The file is larger than 256 MB"; return out; }
    std::string bytes;
    if (!ReadFile(file, bytes)) { out.error = "Could not read the file"; return out; }
    const auto* data = reinterpret_cast<const stbi_uc*>(bytes.data());
    const int length = static_cast<int>(bytes.size());
    auto cancelled = [&] { return cancel && cancel->load(); };

    GifInfo gif;
    const bool isGif = ReadGifInfo(bytes, gif);
    int w = gif.width, h = gif.height, comp = 0;
    if (!isGif && !stbi_info_from_memory(data, length, &w, &h, &comp)) { out.error = "Not a GIF, PNG or JPG picture"; return out; }
    if (static_cast<int64_t>(w) * h > kMaxPixels) { out.error = "The picture is too large"; return out; }
    out.sourceWidth = w;
    out.sourceHeight = h;
    out.sourceFrames = isGif ? gif.frames : 1;

    // Small enough for the screen, then for memory: first fewer frames, then smaller ones
    const int limit = isGif ? maxHeight : 1080;
    double scale = std::min({1.0, static_cast<double>(limit) / h, limit * 16.0 / 9.0 / w});
    int keepEvery = 1;
    auto size = [&](int v) { return std::max(1, static_cast<int>(std::lround(v * scale))); };
    auto kept = [&] { return (out.sourceFrames + keepEvery - 1) / keepEvery; };
    while (static_cast<double>(size(w)) * size(h) * 4.0 * kept() > static_cast<double>(maxBytes) && size(w) * size(h) > 64) {
        if (keepEvery < 3 && kept() > 24) ++keepEvery;
        else scale *= 0.85;
    }
    while (static_cast<double>(size(w)) * size(h) * 4.0 * kept() > static_cast<double>(maxBytes)) ++keepEvery;
    out.width = size(w);
    out.height = size(h);

    if (!isGif) {
        stbi_uc* pixels = stbi_load_from_memory(data, length, &w, &h, &comp, 4);
        if (!pixels) { out.error = "The picture is damaged"; return out; }
        out.frames.push_back(Shrink(pixels, w, h, out.width, out.height));
        out.seconds.push_back(1.0f);
        stbi_image_free(pixels);
        return out;
    }

    int index = 0;
    auto add = [&](const stbi_uc* pixels, int delay) {
        if (index++ % keepEvery == 0) { out.frames.push_back(Shrink(pixels, w, h, out.width, out.height)); out.seconds.push_back(FrameSeconds(delay)); }
        else out.seconds.back() += FrameSeconds(delay); // Skipped: the one before stays longer
        return !cancelled() && index < gif.frames;
    };
    if (static_cast<int64_t>(w) * h * 4 * gif.frames <= kDecodeAtOnce) {
        int* delays = nullptr;
        int gw = 0, gh = 0, layers = 0;
        stbi_uc* all = stbi_load_gif_from_memory(data, length, &delays, &gw, &gh, &layers, &comp, 4);
        for (int i = 0; all && gw == w && gh == h && i < layers; ++i) if (!add(all + static_cast<size_t>(i) * static_cast<size_t>(w) * static_cast<size_t>(h) * 4, delays ? delays[i] : 100)) break;
        stbi_image_free(all);
        stbi_image_free(delays);
    }
    if (out.frames.empty() && !cancelled()) ForEachGifFrame(bytes, add); // Too large to decode at once, or damaged near the end
    if (out.frames.empty()) out.error = "The GIF is damaged";
    return out;
}

// -----------------------------------------------------------------------------
// Slots
// -----------------------------------------------------------------------------

namespace {
struct SlotName { const char* id; const char* label; };
constexpr SlotName kSlotNames[] = {
    {"studio", "Whole Studio"}, {"hub", "Project Hub"}, {"explorer", "Explorer"}, {"properties", "Properties"},
    {"scriptEditor", "Script Editor"}, {"output", "Output"}, {"assetBrowser", "Asset Browser"}, {"teamCreate", "Team Create"},
};
static_assert(std::size(kSlotNames) == AnimatedBackgrounds::kSlots);
} // namespace

const char* AnimatedBackgrounds::Id(BackgroundSlot slot) { return kSlotNames[static_cast<size_t>(slot)].id; }
const char* AnimatedBackgrounds::Label(BackgroundSlot slot) { return kSlotNames[static_cast<size_t>(slot)].label; }

AnimatedBackgrounds::~AnimatedBackgrounds() {
    for (Slot& s : m_slots) if (s.job) *s.job->cancel = true;
}

void AnimatedBackgrounds::Shutdown() {
    for (Slot& s : m_slots) {
        if (s.job) *s.job->cancel = true;
        if (s.texture) glDeleteTextures(1, &s.texture);
        s.texture = 0;
        s.picture.reset();
        s.job.reset();
        s.shownPath.clear();
    }
    m_old.clear(); // Waits for them
}

void AnimatedBackgrounds::Update(float dt, bool paused) {
    using namespace std::chrono_literals;
    std::erase_if(m_old, [](const std::shared_ptr<Job>& job) { return job->result.wait_for(0s) == std::future_status::ready; });

    for (Slot& s : m_slots) {
        const BackgroundSettings& want = s.settings;
        if (want.path != s.shownPath || want.maxHeight != s.shownHeight) { // Another picture
            s.shownPath = want.path;
            s.shownHeight = want.maxHeight;
            s.picture.reset();
            if (s.job) {
                const bool shared = std::any_of(m_slots.begin(), m_slots.end(), [&](const Slot& o) { return &o != &s && o.job == s.job; });
                if (!shared) { *s.job->cancel = true; m_old.push_back(s.job); }
                s.job.reset();
            }
            if (s.texture) { glDeleteTextures(1, &s.texture); s.texture = 0; }
            if (!want.path.empty()) {
                for (const Slot& o : m_slots) if (&o != &s && o.job && o.job->path == want.path && o.job->maxHeight == want.maxHeight) s.job = o.job;
                if (!s.job) {
                    s.job = std::make_shared<Job>();
                    s.job->path = want.path;
                    s.job->maxHeight = want.maxHeight;
                    s.job->result = std::async(std::launch::async, [path = want.path, height = want.maxHeight, cancel = s.job->cancel] {
                        return std::make_shared<DecodedPicture>(DecodePicture(path, height, kMaxPictureBytes, cancel.get()));
                    }).share();
                }
            }
        }

        bool upload = false;
        if (!s.picture && s.job && s.job->result.wait_for(0s) == std::future_status::ready) {
            s.picture = s.job->result.get();
            s.frame = 0;
            s.time = 0.0f;
            if (s.picture->error.empty()) {
                glGenTextures(1, &s.texture);
                glBindTexture(GL_TEXTURE_2D, s.texture);
                for (const auto& [key, value] : {std::pair<GLenum, GLint>{GL_TEXTURE_MIN_FILTER, GL_LINEAR}, {GL_TEXTURE_MAG_FILTER, GL_LINEAR}, {GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE}, {GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE}}) glTexParameteri(GL_TEXTURE_2D, key, value);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s.picture->width, s.picture->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                upload = true;
            }
        }
        if (!s.picture || s.texture == 0) continue;

        const size_t count = s.picture->frames.size();
        if (count > 1 && !paused) {
            s.time += dt * std::clamp(want.speed, 0.25f, 2.0f);
            for (size_t steps = 0; s.time >= s.picture->seconds[s.frame] && steps < count; ++steps) {
                s.time -= s.picture->seconds[s.frame];
                s.frame = (s.frame + 1) % count;
                upload = true;
            }
        }
        if (upload) {
            glBindTexture(GL_TEXTURE_2D, s.texture);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, s.picture->width, s.picture->height, GL_RGBA, GL_UNSIGNED_BYTE, s.picture->frames[s.frame].data());
            glBindTexture(GL_TEXTURE_2D, 0);
        }
    }
}

bool AnimatedBackgrounds::Draw(ImDrawList* draw, BackgroundSlot slot, ImVec2 low, ImVec2 high, float rounding) const {
    const Slot& s = m_slots[static_cast<size_t>(slot)];
    const float w = high.x - low.x, h = high.y - low.y;
    if (s.texture == 0 || !s.picture || w <= 0.0f || h <= 0.0f) return false;
    const ImTextureID texture = static_cast<ImTextureID>(s.texture);
    const ImU32 color = ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, std::clamp(s.settings.opacity, 0.0f, 1.0f)));
    const float pw = static_cast<float>(s.picture->width), ph = static_cast<float>(s.picture->height);

    if (s.settings.fit == FitMode::Tile) {
        float scale = 1.0f;
        while (w / (pw * scale) * (h / (ph * scale)) > 1500.0f) scale *= 1.5f; // A tiny picture
        const float tw = pw * scale, th = ph * scale;
        draw->PushClipRect(low, high, true);
        for (float y = low.y; y < high.y; y += th) for (float x = low.x; x < high.x; x += tw) draw->AddImage(texture, ImVec2(x, y), ImVec2(x + tw, y + th), ImVec2(0, 0), ImVec2(1, 1), color);
        draw->PopClipRect();
    } else {
        ImVec2 uv0(0.0f, 0.0f), uv1(1.0f, 1.0f);
        if (s.settings.fit == FitMode::Cover) { // Cut off what does not fit, evenly on both sides
            const float panel = w / h, picture = pw / ph;
            if (picture > panel) { const float cut = (1.0f - panel / picture) * 0.5f; uv0.x = cut; uv1.x = 1.0f - cut; }
            else { const float cut = (1.0f - picture / panel) * 0.5f; uv0.y = cut; uv1.y = 1.0f - cut; }
        }
        draw->AddImageRounded(texture, low, high, uv0, uv1, color, rounding);
    }
    ImVec4 cover = s.settings.tint;
    cover.w = std::clamp(s.settings.darken, 0.0f, 1.0f);
    if (cover.w > 0.0f) draw->AddRectFilled(low, high, ImGui::GetColorU32(cover), rounding);
    return true;
}

std::string AnimatedBackgrounds::Status(BackgroundSlot slot) const {
    const Slot& s = m_slots[static_cast<size_t>(slot)];
    if (s.settings.path.empty()) return "";
    if (!s.picture) return "Loading...";
    const DecodedPicture& p = *s.picture;
    if (!p.error.empty()) return p.error;
    char text[160];
    int n = std::snprintf(text, sizeof(text), "%d x %d", p.width, p.height);
    if (p.width != p.sourceWidth) n += std::snprintf(text + n, sizeof(text) - n, " (from %d x %d)", p.sourceWidth, p.sourceHeight);
    if (p.sourceFrames > 1) n += std::snprintf(text + n, sizeof(text) - n, ", %zu frames", p.frames.size());
    std::snprintf(text + n, sizeof(text) - n, ", %.0f MB", static_cast<double>(p.Bytes()) / (1024.0 * 1024.0));
    return text;
}

size_t AnimatedBackgrounds::Bytes() const {
    size_t bytes = 0;
    std::vector<const DecodedPicture*> seen;
    for (const Slot& s : m_slots) {
        if (!s.picture || std::find(seen.begin(), seen.end(), s.picture.get()) != seen.end()) continue;
        seen.push_back(s.picture.get());
        bytes += s.picture->Bytes();
    }
    return bytes;
}

} // namespace velvet

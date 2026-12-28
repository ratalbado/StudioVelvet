#include "engine/ui/UiSystem.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <unordered_set>

#include <glad/gl.h>
#include <stb_image.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <RmlUi/Core.h>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"

namespace velvet {

namespace {

// -----------------------------------------------------------------------------
// Starter Anime Action-RPG HUD (assets/ui/hud.rml & assets/ui/hud.rcss)
// -----------------------------------------------------------------------------

constexpr const char* kStarterHudRml = R"RML(<rml>
<head>
    <title>Anime Action-RPG HUD</title>
    <link type="text/rcss" href="hud.rcss"/>
</head>
<body>
    <div id="hud-root">
        <!-- Top-Left: Stylized Character Status & HP / Energy Bars -->
        <div id="hero-card">
            <div class="card-header">
                <span class="hero-name">AETHER KNIGHT</span>
                <span id="status-badge">LV. 80</span>
            </div>
            <div class="bar-track">
                <div id="hp-fill" class="bar-fill hp-color"></div>
            </div>
            <div class="bar-meta">
                <span id="hp-text">1000 / 1000 HP</span>
                <span id="mouse-mode-hint">TAB: Lock Camera</span>
            </div>
            <div class="bar-track energy-track">
                <div id="energy-fill" class="bar-fill energy-color"></div>
            </div>
        </div>

        <!-- Top-Right: Menu Toggle Button -->
        <div id="top-right">
            <button id="menu-btn" class="hud-btn">MENU</button>
        </div>

        <!-- Bottom-Center: 3 Genshin/ZZZ-Style Skill Cooldown Slots -->
        <div id="skill-bar">
            <div id="skill-1" class="skill-slot">
                <div class="skill-key">1</div>
                <div class="skill-label">SLASH</div>
                <div id="cd-1" class="skill-cd">READY</div>
            </div>
            <div id="skill-2" class="skill-slot">
                <div class="skill-key">2</div>
                <div class="skill-label">BURST</div>
                <div id="cd-2" class="skill-cd">READY</div>
            </div>
            <div id="skill-3" class="skill-slot">
                <div class="skill-key">3</div>
                <div class="skill-label">HEAL</div>
                <div id="cd-3" class="skill-cd">READY</div>
            </div>
        </div>

        <!-- Center Overlay: Clickable Pause / Quick Action Menu (Hidden by default) -->
        <div id="menu-panel" class="hidden">
            <div class="menu-title">TACTICAL MENU</div>
            <div class="menu-subtitle">Click buttons below (gameProcessed = true)</div>
            <button id="btn-heal" class="menu-action">RESTORE FULL HP</button>
            <button id="btn-bloom" class="menu-action">TOGGLE HDR BLOOM</button>
            <button id="btn-close-menu" class="menu-action menu-close">RESUME COMBAT</button>
        </div>
    </div>
</body>
</rml>
)RML";

constexpr const char* kStarterHudRcss = R"RCSS(
body {
    font-family: sans-serif;
    width: 100%;
    height: 100%;
    margin: 0;
    padding: 0;
    pointer-events: none;
    color: #f4f7ff;
}

/* RmlUi has no built-in styles: without this every <div> flows like text */
div { display: block; }

#hud-root {
    position: relative;
    width: 100%;
    height: 100%;
    pointer-events: none;
}

.hidden {
    display: none;
}

/* Top-Left Hero Status Card */
#hero-card {
    position: absolute;
    top: 22dp;
    left: 22dp;
    width: 280dp;
    padding: 12dp 16dp;
    background-color: rgba(14, 18, 30, 205);
    border-left: 4dp #38d9ff;
    border-top: 1dp rgba(140, 220, 255, 80);
    border-right: 1dp rgba(140, 220, 255, 50);
    border-bottom: 1dp rgba(140, 220, 255, 50);
    border-radius: 6dp;
}

.card-header {
    display: flex;
    justify-content: space-between;
    align-items: center;
    margin-bottom: 8dp;
}

.hero-name {
    font-size: 15dp;
    font-weight: bold;
    color: #ffffff;
}

#status-badge {
    font-size: 11dp;
    font-weight: bold;
    color: #101522;
    background-color: #ffd15c;
    padding: 2dp 7dp;
    border-radius: 3dp;
}

.bar-track {
    width: 100%;
    height: 12dp;
    background-color: rgba(255, 255, 255, 28);
    border-radius: 3dp;
    overflow: hidden;
}

.energy-track {
    height: 6dp;
    margin-top: 6dp;
}

.bar-fill {
    height: 100%;
    transition: width 0.16s quadratic-out;
}

.hp-color {
    width: 100%;
    background-color: #3be68c;
}

.hp-low {
    background-color: #ff4757;
}

.energy-color {
    width: 85%;
    background-color: #38c9ff;
}

.bar-meta {
    display: flex;
    justify-content: space-between;
    margin-top: 5dp;
    font-size: 11dp;
    color: #c9d8f2;
}

/* Top-Right Menu Button */
#top-right {
    position: absolute;
    top: 22dp;
    right: 22dp;
    pointer-events: auto;
}

.hud-btn {
    display: block;
    padding: 9dp 18dp;
    font-size: 13dp;
    font-weight: bold;
    color: #ffffff;
    background-color: rgba(18, 24, 40, 220);
    border: 1.5dp #45d0ff;
    border-radius: 5dp;
    cursor: pointer;
    transition: background-color 0.12s;
}

.hud-btn:hover, .hud-btn.hovered {
    background-color: rgba(48, 165, 230, 230);
    border-color: #ffffff;
}

/* Bottom-Center Skill Slots */
#skill-bar {
    position: absolute;
    bottom: 24dp;
    left: 50%;
    width: 282dp;
    margin-left: -141dp;
    display: flex;
    justify-content: space-between;
    pointer-events: auto;
}

.skill-slot {
    width: 84dp;
    height: 78dp;
    background-color: rgba(15, 19, 32, 220);
    border: 2dp #48c9ff;
    border-radius: 8dp;
    text-align: center;
    padding-top: 6dp;
    box-sizing: border-box;
    cursor: pointer;
    transition: transform 0.1s, border-color 0.12s, background-color 0.12s;
}

.skill-slot:hover, .skill-slot.hovered {
    border-color: #ffe066;
    background-color: rgba(34, 52, 86, 235);
    transform: translateY(-4dp);
}

.skill-slot.on-cooldown {
    border-color: rgba(130, 140, 165, 140);
    background-color: rgba(16, 18, 26, 200);
}

.skill-key {
    font-size: 11dp;
    font-weight: bold;
    color: #ffd15c;
}

.skill-label {
    font-size: 13dp;
    font-weight: bold;
    color: #ffffff;
    margin-top: 4dp;
}

.skill-cd {
    font-size: 11dp;
    font-weight: bold;
    color: #5cf2a4;
    margin-top: 7dp;
}

.on-cooldown .skill-cd {
    color: #ff8c66;
}

/* Center Tactical Menu Modal */
#menu-panel {
    position: absolute;
    top: 50%;
    left: 50%;
    width: 300dp;
    margin-left: -150dp;
    margin-top: -120dp;
    padding: 20dp;
    background-color: rgba(12, 16, 28, 240);
    border: 2dp #48c9ff;
    border-radius: 10dp;
    pointer-events: auto;
    text-align: center;
}

.menu-title {
    font-size: 18dp;
    font-weight: bold;
    color: #ffd15c;
    margin-bottom: 4dp;
}

.menu-subtitle {
    font-size: 11dp;
    color: #a9b8d4;
    margin-bottom: 14dp;
}

.menu-action {
    display: block;
    width: 100%;
    padding: 10dp;
    margin-bottom: 8dp;
    font-size: 13dp;
    font-weight: bold;
    color: #ffffff;
    background-color: rgba(36, 52, 84, 230);
    border: 1dp #52c8ff;
    border-radius: 5dp;
    cursor: pointer;
}

.menu-action:hover {
    background-color: rgba(54, 150, 225, 240);
}

.menu-close {
    background-color: rgba(165, 42, 62, 230);
    border-color: #ff7a8a;
    margin-bottom: 0;
}

.menu-close:hover {
    background-color: rgba(215, 58, 82, 245);
}
)RCSS";

} // namespace

void WriteStarterHudFiles(const std::filesystem::path& projectRoot) {
    const std::filesystem::path folder = projectRoot / "assets/ui";
    if (!std::filesystem::exists(folder / "hud.rml")) WriteFileAtomic(folder / "hud.rml", kStarterHudRml);
    if (!std::filesystem::exists(folder / "hud.rcss")) WriteFileAtomic(folder / "hud.rcss", kStarterHudRcss);
}

namespace {

// RmlUi only knows a font by its exact family name and has no generic families. So the first font
// found is also registered as "sans-serif", which .rcss files can rely on every PC to have.
void RegisterSansSerif(const std::string& regular, const std::string& bold) {
    static std::string regularData, boldData; // RmlUi keeps pointing at these
    auto add = [](const std::string& data, Rml::Style::FontWeight weight) {
        const Rml::Span<const Rml::byte> bytes(reinterpret_cast<const Rml::byte*>(data.data()), data.size());
        Rml::LoadFontFace(bytes, "sans-serif", Rml::Style::FontStyle::Normal, weight, false);
    };
    if (!ReadFile(regular, regularData)) return;
    add(regularData, Rml::Style::FontWeight::Normal);
    add(ReadFile(bold, boldData) ? boldData : regularData, Rml::Style::FontWeight::Bold);
}

void LoadDefaultSystemFonts() {
    const std::pair<const char*, const char*> candidates[] = { // Regular, bold
        {"assets/fonts/default.ttf", ""},
        {"C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/segoeuib.ttf"},
        {"C:/Windows/Fonts/arial.ttf", "C:/Windows/Fonts/arialbd.ttf"},
        {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"},
        {"/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf"},
        {"/System/Library/Fonts/Helvetica.ttc", ""},
        {"/Library/Fonts/Arial.ttf", "/Library/Fonts/Arial Bold.ttf"}
    };
    bool loadedFallback = false;
    for (const auto& [regular, bold] : candidates) {
        if (!std::filesystem::exists(regular) || !Rml::LoadFontFace(regular, !loadedFallback)) continue;
        if (!loadedFallback) RegisterSansSerif(regular, bold);
        loadedFallback = true;
        if (std::filesystem::exists(bold)) Rml::LoadFontFace(bold);
    }
    if (!loadedFallback) {
        Logger::Warn("No system .ttf font found — place a font at assets/fonts/default.ttf for RmlUi text.");
    }
}

// -----------------------------------------------------------------------------
// Custom RmlSystemInterface (Routes RmlUi logs & timing cleanly to our engine)
// -----------------------------------------------------------------------------

class VelvetRmlSystemInterface final : public Rml::SystemInterface {
public:
    VelvetRmlSystemInterface() : m_start(std::chrono::steady_clock::now()) {}

    double GetElapsedTime() override {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - m_start).count();
    }

    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        if (type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT) {
            Logger::Error("[RmlUi] " + message);
        } else if (type == Rml::Log::LT_WARNING) {
            Logger::Warn("[RmlUi] " + message);
        }
        return true;
    }

private:
    std::chrono::steady_clock::time_point m_start;
};

// -----------------------------------------------------------------------------
// Custom RmlRenderInterface_GL3 (Uses project's existing GLAD GL 3.3 + stb_image)
// -----------------------------------------------------------------------------

const char* kRmlVertSrc = R"GLSL(#version 330 core
layout (location = 0) in vec2 aPos;
layout (location = 1) in vec4 aColor;
layout (location = 2) in vec2 aUV;

uniform mat4 uTransform;
uniform vec2 uTranslate;

out vec4 vColor;
out vec2 vUV;

void main() {
    vColor = aColor;
    vUV = aUV;
    vec2 pos = aPos + uTranslate;
    gl_Position = uTransform * vec4(pos, 0.0, 1.0);
}
)GLSL";

const char* kRmlFragSrc = R"GLSL(#version 330 core
in vec4 vColor;
in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uTex;
uniform int uUseTex;

void main() {
    if (uUseTex != 0) {
        FragColor = vColor * texture(uTex, vUV);
    } else {
        FragColor = vColor;
    }
}
)GLSL";

struct CompiledRmlGeo {
    GLuint  vao = 0;
    GLuint  vbo = 0;
    GLuint  ebo = 0;
    GLsizei indexCount = 0;
};

class VelvetRmlRenderInterface final : public Rml::RenderInterface {
public:
    bool Init() {
        auto compile = [](GLenum type, const char* src) -> GLuint {
            GLuint s = glCreateShader(type);
            glShaderSource(s, 1, &src, nullptr);
            glCompileShader(s);
            GLint ok = 0;
            glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
            if (!ok) {
                char log[512];
                glGetShaderInfoLog(s, sizeof(log), nullptr, log);
                Logger::Error(std::string("[RmlUi GL3] Shader error: ") + log);
                glDeleteShader(s);
                return 0;
            }
            return s;
        };
        GLuint vs = compile(GL_VERTEX_SHADER, kRmlVertSrc);
        GLuint fs = compile(GL_FRAGMENT_SHADER, kRmlFragSrc);
        if (!vs || !fs) { if (vs) glDeleteShader(vs); if (fs) glDeleteShader(fs); return false; }

        m_prog = glCreateProgram();
        glAttachShader(m_prog, vs);
        glAttachShader(m_prog, fs);
        glLinkProgram(m_prog);
        glDeleteShader(vs);
        glDeleteShader(fs);

        u_transform = glGetUniformLocation(m_prog, "uTransform");
        u_translate = glGetUniformLocation(m_prog, "uTranslate");
        u_tex       = glGetUniformLocation(m_prog, "uTex");
        u_useTex    = glGetUniformLocation(m_prog, "uUseTex");
        return m_prog != 0;
    }

    void Shutdown() {
        if (m_prog) { glDeleteProgram(m_prog); m_prog = 0; }
    }

    // Saves full OpenGL 3.3 state so 3D scene & Dear ImGui never glitch
    void BeginFrame(int width, int height) {
        m_vpW = std::max(1, width);
        m_vpH = std::max(1, height);

        glGetIntegerv(GL_VIEWPORT, m_savedViewport);
        glGetIntegerv(GL_SCISSOR_BOX, m_savedScissorBox);
        glGetIntegerv(GL_CURRENT_PROGRAM, &m_savedProgram);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &m_savedVao);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &m_savedActiveTex);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &m_savedTex2D);
        glGetIntegerv(GL_BLEND_SRC_RGB, &m_savedBlendSrcRgb);
        glGetIntegerv(GL_BLEND_DST_RGB, &m_savedBlendDstRgb);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &m_savedBlendSrcAlpha);
        glGetIntegerv(GL_BLEND_DST_ALPHA, &m_savedBlendDstAlpha);
        m_savedScissor = glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE;
        m_savedBlend   = glIsEnabled(GL_BLEND) == GL_TRUE;
        m_savedDepth   = glIsEnabled(GL_DEPTH_TEST) == GL_TRUE;
        m_savedCull    = glIsEnabled(GL_CULL_FACE) == GL_TRUE;

        glViewport(0, 0, m_vpW, m_vpH);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_SCISSOR_TEST);
        glEnable(GL_BLEND);
        // RmlUi 6.x uses premultiplied alpha for crisp text & semi-transparent UI
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

        m_projection = glm::ortho(0.0f, static_cast<float>(m_vpW), static_cast<float>(m_vpH), 0.0f, -10000.0f, 10000.0f);
        m_transform = m_projection;

        glUseProgram(m_prog);
        glUniform1i(u_tex, 0);
        glUniformMatrix4fv(u_transform, 1, GL_FALSE, glm::value_ptr(m_transform));
    }

    void EndFrame() {
        glUseProgram(static_cast<GLuint>(m_savedProgram));
        glBindVertexArray(static_cast<GLuint>(m_savedVao));
        glActiveTexture(static_cast<GLenum>(m_savedActiveTex));
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(m_savedTex2D));
        glViewport(m_savedViewport[0], m_savedViewport[1], m_savedViewport[2], m_savedViewport[3]);
        glScissor(m_savedScissorBox[0], m_savedScissorBox[1], m_savedScissorBox[2], m_savedScissorBox[3]);
        glBlendFuncSeparate(
            static_cast<GLenum>(m_savedBlendSrcRgb), static_cast<GLenum>(m_savedBlendDstRgb),
            static_cast<GLenum>(m_savedBlendSrcAlpha), static_cast<GLenum>(m_savedBlendDstAlpha)
        );
        if (m_savedScissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
        if (m_savedBlend)   glEnable(GL_BLEND);        else glDisable(GL_BLEND);
        if (m_savedDepth)   glEnable(GL_DEPTH_TEST);   else glDisable(GL_DEPTH_TEST);
        if (m_savedCull)    glEnable(GL_CULL_FACE);    else glDisable(GL_CULL_FACE);
    }

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override {
        auto* geo = new CompiledRmlGeo();
        geo->indexCount = static_cast<GLsizei>(indices.size());

        glGenVertexArrays(1, &geo->vao);
        glGenBuffers(1, &geo->vbo);
        glGenBuffers(1, &geo->ebo);

        glBindVertexArray(geo->vao);
        glBindBuffer(GL_ARRAY_BUFFER, geo->vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(Rml::Vertex)), vertices.data(), GL_STATIC_DRAW);

        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, geo->ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(int)), indices.data(), GL_STATIC_DRAW);

        constexpr GLsizei stride = sizeof(Rml::Vertex);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Rml::Vertex, position)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, reinterpret_cast<void*>(offsetof(Rml::Vertex, colour)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Rml::Vertex, tex_coord)));

        glBindVertexArray(0);
        return reinterpret_cast<Rml::CompiledGeometryHandle>(geo);
    }

    void RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation, Rml::TextureHandle texture) override {
        auto* geo = reinterpret_cast<CompiledRmlGeo*>(handle);
        if (!geo || geo->vao == 0) return;

        glUseProgram(m_prog);
        glUniformMatrix4fv(u_transform, 1, GL_FALSE, glm::value_ptr(m_transform));
        glUniform2f(u_translate, translation.x, translation.y);

        if (texture != 0) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture));
            glUniform1i(u_useTex, 1);
        } else {
            glUniform1i(u_useTex, 0);
        }

        glBindVertexArray(geo->vao);
        glDrawElements(GL_TRIANGLES, geo->indexCount, GL_UNSIGNED_INT, nullptr);
    }

    void ReleaseGeometry(Rml::CompiledGeometryHandle handle) override {
        auto* geo = reinterpret_cast<CompiledRmlGeo*>(handle);
        if (!geo) return;
        if (geo->ebo) glDeleteBuffers(1, &geo->ebo);
        if (geo->vbo) glDeleteBuffers(1, &geo->vbo);
        if (geo->vao) glDeleteVertexArrays(1, &geo->vao);
        delete geo;
    }

    Rml::TextureHandle LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String& source) override {
        stbi_set_flip_vertically_on_load(0);
        int w = 0, h = 0, comp = 0;
        unsigned char* pix = stbi_load(source.c_str(), &w, &h, &comp, 4);
        if (!pix) {
            Logger::Error("[RmlUi] Failed to load UI texture: " + source);
            return 0;
        }
        // Premultiply RGB by Alpha for RmlUi 6.x blending
        for (int i = 0; i < w * h * 4; i += 4) {
            unsigned int a = pix[i + 3];
            pix[i + 0] = static_cast<unsigned char>((pix[i + 0] * a) / 255u);
            pix[i + 1] = static_cast<unsigned char>((pix[i + 1] * a) / 255u);
            pix[i + 2] = static_cast<unsigned char>((pix[i + 2] * a) / 255u);
        }
        texture_dimensions = {w, h};
        Rml::TextureHandle tex = GenerateTexture(Rml::Span<const Rml::byte>(pix, static_cast<size_t>(w * h * 4)), texture_dimensions);
        stbi_image_free(pix);
        return tex;
    }

    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) override {
        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, source_dimensions.x, source_dimensions.y,
                     0, GL_RGBA, GL_UNSIGNED_BYTE, source.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        return static_cast<Rml::TextureHandle>(tex);
    }

    void ReleaseTexture(Rml::TextureHandle texture_handle) override {
        GLuint tex = static_cast<GLuint>(texture_handle);
        if (tex != 0) glDeleteTextures(1, &tex);
    }

    void EnableScissorRegion(bool enable) override {
        if (enable) glEnable(GL_SCISSOR_TEST);
        else glDisable(GL_SCISSOR_TEST);
    }

    void SetScissorRegion(Rml::Rectanglei region) override {
        int x = region.Left();
        int y = m_vpH - (region.Top() + region.Height());
        glScissor(x, y, region.Width(), region.Height());
    }

    void SetTransform(const Rml::Matrix4f* transform) override {
        if (transform) {
            m_transform = m_projection * glm::make_mat4(transform->data());
        } else {
            m_transform = m_projection;
        }
    }

private:
    GLuint m_prog = 0;
    GLint  u_transform = -1;
    GLint  u_translate = -1;
    GLint  u_tex       = -1;
    GLint  u_useTex    = -1;

    int m_vpW = 1, m_vpH = 1;
    glm::mat4 m_projection{1.0f};
    glm::mat4 m_transform{1.0f};

    // Saved OpenGL 3.3 state
    GLint m_savedViewport[4]{};
    GLint m_savedScissorBox[4]{};
    GLint m_savedProgram = 0, m_savedVao = 0, m_savedActiveTex = 0, m_savedTex2D = 0;
    GLint m_savedBlendSrcRgb = 0, m_savedBlendDstRgb = 0, m_savedBlendSrcAlpha = 0, m_savedBlendDstAlpha = 0;
    bool  m_savedScissor = false, m_savedBlend = false, m_savedDepth = false, m_savedCull = false;
};

// DOM Event Listener forwarding clicks & hovers into UiSystem's main-thread queue
class DomEventBridge final : public Rml::EventListener {
public:
    DomEventBridge(std::vector<UiCallbackEvent>* queue, entt::entity guiEnt, std::string elemId)
        : m_queue(queue), m_guiEnt(guiEnt), m_elemId(std::move(elemId)) {}

    void ProcessEvent(Rml::Event& event) override {
        if (!m_queue) return;
        const Rml::String& type = event.GetType();
        if (type == "click") {
            m_queue->push_back({m_guiEnt, m_elemId, true, false});
            event.StopPropagation();
        } else if (type == "mouseover") {
            m_queue->push_back({m_guiEnt, m_elemId, false, true});
        } else if (type == "mouseout") {
            m_queue->push_back({m_guiEnt, m_elemId, false, false});
        }
    }

private:
    std::vector<UiCallbackEvent>* m_queue;
    entt::entity m_guiEnt;
    std::string  m_elemId;
};

struct LoadedScreenGui {
    Rml::ElementDocument* document = nullptr;
    std::string loadedPath;
    std::vector<std::unique_ptr<DomEventBridge>> listeners;
    std::unordered_set<std::string> clickRegistered;
    std::unordered_set<std::string> hoverRegistered;
};

} // namespace

// -----------------------------------------------------------------------------
// UiSystem::Impl
// -----------------------------------------------------------------------------

struct UiSystem::Impl {
    VelvetRmlSystemInterface sysInterface;
    VelvetRmlRenderInterface renderInterface;
    Rml::Context* context = nullptr;
    bool initialized = false;

    const World* boundWorld = nullptr;
    std::unordered_map<entt::entity, LoadedScreenGui> docs;
    std::vector<UiCallbackEvent> pendingEvents;

    // RmlUi frees a closed document on its next Context::Update and calls its listeners one last
    // time while doing so. Listeners of closed documents wait here until that has happened.
    std::vector<std::unique_ptr<DomEventBridge>> retiredListeners;

    bool prevLeftDown  = false;
    bool prevRightDown = false;
    int  vpW = 960, vpH = 540;

    void UnloadDoc(LoadedScreenGui& entry) {
        for (auto& listener : entry.listeners) retiredListeners.push_back(std::move(listener));
        entry.listeners.clear();
        entry.clickRegistered.clear();
        entry.hoverRegistered.clear();
        if (entry.document && context) {
            entry.document->Close();
            entry.document = nullptr;
        }
        entry.loadedPath.clear();
    }

    Rml::ElementDocument* EnsureDocument(World& world, entt::entity e, const ScreenGuiComponent& sg) {
        if (!initialized || !context || sg.documentPath.empty()) return nullptr;
        if (boundWorld != &world) {
            for (auto& [ent, d] : docs) UnloadDoc(d);
            docs.clear();
            pendingEvents.clear();
            boundWorld = &world;
        }

        auto& entry = docs[e];
        if (entry.document && entry.loadedPath == sg.documentPath) {
            return entry.document;
        }

        UnloadDoc(entry);
        entry.document = context->LoadDocument(sg.documentPath);
        entry.loadedPath = sg.documentPath;
        if (entry.document) {
            entry.document->SetProperty("z-index", std::to_string(sg.zIndex));
            if (sg.enabled) entry.document->Show();
            else entry.document->Hide();
        }
        return entry.document;
    }

    Rml::Element* FindElement(World& world, entt::entity guiEntity, const std::string& elemId) {
        if (!world.IsValid(guiEntity)) return nullptr;
        auto* sg = world.Registry().try_get<ScreenGuiComponent>(guiEntity);
        if (!sg) return nullptr;
        Rml::ElementDocument* doc = EnsureDocument(world, guiEntity, *sg);
        return doc ? doc->GetElementById(elemId) : nullptr;
    }
};

// -----------------------------------------------------------------------------
// UiSystem Public Methods
// -----------------------------------------------------------------------------

UiSystem::UiSystem() : m_impl(std::make_unique<Impl>()) {}
UiSystem::~UiSystem() { Shutdown(); }

bool UiSystem::Init() {
    if (m_impl->initialized) return true;

    if (!m_impl->renderInterface.Init()) return false;

    Rml::SetSystemInterface(&m_impl->sysInterface);
    Rml::SetRenderInterface(&m_impl->renderInterface);
    if (!Rml::Initialise()) {
        Logger::Error("Rml::Initialise() failed!");
        return false;
    }

    LoadDefaultSystemFonts();

    m_impl->context = Rml::CreateContext("VelvetHudContext", Rml::Vector2i(960, 540));
    if (!m_impl->context) {
        Logger::Error("Failed to create RmlUi context!");
        Rml::Shutdown();
        return false;
    }

    m_impl->initialized = true;
    Logger::Info("RmlUi 6.x Game HUD initialized (custom GLAD OpenGL 3.3 renderer).");
    return true;
}

void UiSystem::Shutdown() {
    if (!m_impl || !m_impl->initialized) return;
    UnloadAll();
    if (m_impl->context) {
        Rml::RemoveContext(m_impl->context->GetName());
        m_impl->context = nullptr;
    }
    Rml::Shutdown();
    m_impl->retiredListeners.clear();
    m_impl->renderInterface.Shutdown();
    m_impl->initialized = false;
}

bool UiSystem::IsInitialized() const {
    return m_impl && m_impl->initialized;
}

void UiSystem::UnloadAll() {
    if (!m_impl) return;
    for (auto& [ent, d] : m_impl->docs) m_impl->UnloadDoc(d);
    m_impl->docs.clear();
    m_impl->pendingEvents.clear();
    m_impl->boundWorld = nullptr;
    m_impl->prevLeftDown = false;
    m_impl->prevRightDown = false;
}

void UiSystem::ReloadAll(World& world) {
    if (!m_impl->initialized) return;

    // Remember registered DOM listeners so live .rml/.rcss reloads keep Lua hooks alive!
    struct SavedHook { entt::entity e; std::string id; bool isClick; };
    std::vector<SavedHook> hooks;
    for (const auto& [ent, d] : m_impl->docs) {
        for (const auto& id : d.clickRegistered) hooks.push_back({ent, id, true});
        for (const auto& id : d.hoverRegistered) hooks.push_back({ent, id, false});
    }

    UnloadAll();
    Rml::Factory::ClearStyleSheetCache();
    Rml::Factory::ClearTemplateCache();

    Update(world, m_impl->vpW, m_impl->vpH);
    for (const auto& h : hooks) {
        if (world.IsValid(h.e)) RegisterDomEvent(world, h.e, h.id, h.isClick);
    }
    Logger::Info("Reloaded all RmlUi .rml/.rcss HUD documents.");
}

void UiSystem::Update(World& world, int viewportW, int viewportH) {
    if (!m_impl->initialized || !m_impl->context) return;

    m_impl->vpW = std::max(1, viewportW);
    m_impl->vpH = std::max(1, viewportH);
    if (m_impl->context->GetDimensions() != Rml::Vector2i(m_impl->vpW, m_impl->vpH)) {
        m_impl->context->SetDimensions(Rml::Vector2i(m_impl->vpW, m_impl->vpH));
    }

    if (m_impl->boundWorld != &world) {
        UnloadAll();
        m_impl->boundWorld = &world;
    }

    // Prune unloaded/destroyed ScreenGui documents
    for (auto it = m_impl->docs.begin(); it != m_impl->docs.end(); ) {
        if (!world.IsValid(it->first) || !world.Registry().all_of<ScreenGuiComponent>(it->first)) {
            m_impl->UnloadDoc(it->second);
            it = m_impl->docs.erase(it);
        } else {
            ++it;
        }
    }

    // Sync StarterGui -> ScreenGui entities
    auto view = world.Registry().view<ScreenGuiComponent>();
    for (entt::entity e : view) {
        if (!world.IsDescendantOf(e, world.GetStarterGui()) && !world.IsDescendantOf(e, world.GetWorkspace())) {
            continue;
        }
        const auto& sg = view.get<ScreenGuiComponent>(e);
        Rml::ElementDocument* doc = m_impl->EnsureDocument(world, e, sg);
        if (!doc) continue;

        doc->SetProperty("z-index", std::to_string(sg.zIndex));
        if (sg.enabled && !doc->IsVisible()) doc->Show();
        else if (!sg.enabled && doc->IsVisible()) doc->Hide();
    }

    m_impl->context->Update();
    m_impl->retiredListeners.clear();
}

void UiSystem::Render(int viewportW, int viewportH) {
    if (!m_impl->initialized || !m_impl->context) return;
    m_impl->renderInterface.BeginFrame(viewportW, viewportH);
    m_impl->context->Render();
    m_impl->renderInterface.EndFrame();
}

bool UiSystem::IsPointerOverUi() const {
    if (!m_impl->initialized || !m_impl->context) return false;
    Rml::Element* hover = m_impl->context->GetHoverElement();
    if (!hover) return false;
    const std::string& tag = hover->GetTagName();
    return tag != "body" && tag != "html" && tag != "#root";
}

bool UiSystem::ProcessPointer(
    float localX, float localY, bool leftDown, bool rightDown, float wheelDeltaY, bool pointerInsideViewport
) {
    if (!m_impl->initialized || !m_impl->context) return false;

    bool consumed = false;
    if (pointerInsideViewport) {
        m_impl->context->ProcessMouseMove(static_cast<int>(localX), static_cast<int>(localY), 0);
        if (std::abs(wheelDeltaY) > 0.001f) {
            if (!m_impl->context->ProcessMouseWheel(Rml::Vector2f(0.0f, -wheelDeltaY), 0)) {
                consumed = true;
            }
        }
    } else {
        m_impl->context->ProcessMouseLeave();
    }

    if (leftDown != m_impl->prevLeftDown) {
        m_impl->prevLeftDown = leftDown;
        if (leftDown) {
            if (!m_impl->context->ProcessMouseButtonDown(0, 0)) consumed = true;
        } else {
            m_impl->context->ProcessMouseButtonUp(0, 0);
        }
    }
    if (rightDown != m_impl->prevRightDown) {
        m_impl->prevRightDown = rightDown;
        if (rightDown) {
            if (!m_impl->context->ProcessMouseButtonDown(1, 0)) consumed = true;
        } else {
            m_impl->context->ProcessMouseButtonUp(1, 0);
        }
    }

    return consumed || IsPointerOverUi();
}

void UiSystem::SetText(World& world, entt::entity guiEntity, const std::string& elementId, const std::string& text) {
    if (Rml::Element* el = m_impl->FindElement(world, guiEntity, elementId)) {
        el->SetInnerRML(text);
    }
}

void UiSystem::SetProperty(World& world, entt::entity guiEntity, const std::string& elementId,
                           const std::string& cssProp, const std::string& value) {
    if (Rml::Element* el = m_impl->FindElement(world, guiEntity, elementId)) {
        el->SetProperty(cssProp, value);
    }
}

void UiSystem::SetClass(World& world, entt::entity guiEntity, const std::string& elementId,
                        const std::string& className, bool active) {
    if (Rml::Element* el = m_impl->FindElement(world, guiEntity, elementId)) {
        el->SetClass(className, active);
    }
}

void UiSystem::SetVisible(World& world, entt::entity guiEntity, const std::string& elementId, bool visible) {
    if (Rml::Element* el = m_impl->FindElement(world, guiEntity, elementId)) {
        el->SetClass("hidden", !visible);
        if (!visible) el->SetProperty("display", "none");
        else el->RemoveProperty("display");
    }
}

std::optional<std::string> UiSystem::GetAttribute(World& world, entt::entity guiEntity,
                                                  const std::string& elementId, const std::string& attr) {
    if (Rml::Element* el = m_impl->FindElement(world, guiEntity, elementId)) {
        if (const Rml::Variant* v = el->GetAttribute(attr)) {
            return v->Get<Rml::String>();
        }
    }
    return std::nullopt;
}

void UiSystem::SetAttribute(World& world, entt::entity guiEntity, const std::string& elementId,
                            const std::string& attr, const std::string& value) {
    if (Rml::Element* el = m_impl->FindElement(world, guiEntity, elementId)) {
        el->SetAttribute(attr, value);
    }
}

void UiSystem::RegisterDomEvent(World& world, entt::entity guiEntity, const std::string& elementId, bool isClick) {
    Rml::Element* el = m_impl->FindElement(world, guiEntity, elementId);
    if (!el) return;

    auto& entry = m_impl->docs[guiEntity];
    if (isClick) {
        if (entry.clickRegistered.contains(elementId)) return;
        entry.clickRegistered.insert(elementId);
        auto listener = std::make_unique<DomEventBridge>(&m_impl->pendingEvents, guiEntity, elementId);
        el->AddEventListener("click", listener.get());
        entry.listeners.push_back(std::move(listener));
    } else {
        if (entry.hoverRegistered.contains(elementId)) return;
        entry.hoverRegistered.insert(elementId);
        auto listener = std::make_unique<DomEventBridge>(&m_impl->pendingEvents, guiEntity, elementId);
        el->AddEventListener("mouseover", listener.get());
        el->AddEventListener("mouseout", listener.get());
        entry.listeners.push_back(std::move(listener));
    }
}

std::vector<UiCallbackEvent> UiSystem::ConsumeUiEvents() {
    std::vector<UiCallbackEvent> out;
    out.swap(m_impl->pendingEvents);
    return out;
}

} // namespace velvet
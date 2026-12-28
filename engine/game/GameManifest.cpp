#include "engine/game/GameManifest.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

#include "engine/core/Json.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"

namespace velvet {

bool SaveGameManifest(const std::filesystem::path& path, const GameManifest& m) {
    const GraphicsSettings& g = m.graphics;
    auto b = [](bool v) { return v ? "true" : "false"; };

    std::ostringstream os;
    os << "{\n"
       << "  \"format\": \"velvet-game\",\n"
       << "  \"version\": 1,\n"
       << "  \"gameName\": " << JsonEscape(m.gameName) << ",\n"
       << "  \"startupScene\": " << JsonEscape(m.startupScene) << ",\n"
       << "  \"window\": { \"width\": " << m.windowWidth << ", \"height\": " << m.windowHeight << " },\n"
       << "  \"graphics\": {\n"
       << "    \"quality\": \"" << GraphicsQualityToString(g.quality) << "\",\n"
       << "    \"renderScale\": " << JsonNumber(g.renderScale) << ",\n"
       << "    \"shadowsEnabled\": " << b(g.shadowsEnabled) << ",\n"
       << "    \"bloomEnabled\": " << b(g.bloomEnabled) << ",\n"
       << "    \"outlinesEnabled\": " << b(g.outlinesEnabled) << ",\n"
       << "    \"maxParticles\": " << g.maxParticles << ",\n"
       << "    \"vsync\": " << b(g.vsync) << ",\n"
       << "    \"fullscreen\": " << b(g.fullscreen) << "\n"
       << "  }\n"
       << "}\n";

    std::ofstream out(path, std::ios::binary);
    out << os.str();
    out.close();
    if (!out) {
        Logger::Error("Failed to write " + PathToUtf8(path));
        return false;
    }
    return true;
}

bool LoadGameManifest(const std::filesystem::path& path, GameManifest& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        Logger::Error("Could not open " + PathToUtf8(path));
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();

    JsonValue root;
    JsonParser parser(ss.str());
    if (!parser.Parse(root) || root.kind != JsonValue::Kind::Object) {
        Logger::Error("Invalid JSON in " + PathToUtf8(path));
        return false;
    }

    GameManifest m;
    if (auto* v = root.Get("gameName"))     m.gameName     = v->AsStr(m.gameName);
    if (auto* v = root.Get("startupScene")) m.startupScene = v->AsStr(m.startupScene);
    if (auto* w = root.Get("window")) {
        if (auto* v = w->Get("width"))  m.windowWidth  = v->AsInt(m.windowWidth);
        if (auto* v = w->Get("height")) m.windowHeight = v->AsInt(m.windowHeight);
    }
    if (auto* g = root.Get("graphics")) {
        GraphicsSettings& s = m.graphics;
        if (auto* v = g->Get("quality")) {
            GraphicsQuality q = s.quality;
            if (!ParseGraphicsQuality(v->AsStr(""), q)) {
                Logger::Warn("Unknown graphics quality in manifest (use Potato, Low, Medium or High).");
            }
            s.SetQuality(q);
        }
        if (auto* v = g->Get("renderScale"))     s.renderScale     = v->AsFloat(s.renderScale);
        if (auto* v = g->Get("shadowsEnabled"))  s.shadowsEnabled  = v->AsBool(s.shadowsEnabled);
        if (auto* v = g->Get("bloomEnabled"))    s.bloomEnabled    = v->AsBool(s.bloomEnabled);
        if (auto* v = g->Get("outlinesEnabled")) s.outlinesEnabled = v->AsBool(s.outlinesEnabled);
        if (auto* v = g->Get("maxParticles"))    s.maxParticles    = v->AsInt(s.maxParticles);
        if (auto* v = g->Get("vsync"))           s.vsync           = v->AsBool(s.vsync);
        if (auto* v = g->Get("fullscreen"))      s.fullscreen      = v->AsBool(s.fullscreen);
        s.Clamp();
    }
    m.windowWidth  = std::clamp(m.windowWidth, 320, 7680);
    m.windowHeight = std::clamp(m.windowHeight, 240, 4320);

    out = std::move(m);
    return true;
}

} // namespace velvet

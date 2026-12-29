#pragma once

// Draws what VfxSim simulates: one glDrawElementsInstanced per layer.

#include <chrono>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <glad/gl.h>
#include <glm/glm.hpp>

#include "engine/render/Shader.hpp"
#include "engine/vfx/VfxSim.hpp"

namespace velvet::vfx {

class Renderer {
public:
    bool Init();
    void Shutdown();
    bool IsReady() const { return static_cast<bool>(m_programs[0][0]); }

    void ReloadCustomShaders() { m_custom.clear(); }
    void ForgetAsset(const std::string& path); // Empty = everything loaded from files

    struct Item { const System* system; const VfxSystemComponent* component; };
    struct View {
        const World& world;
        glm::mat4 view, projection;
        glm::vec3 eye;
        GLuint depthTex = 0, sceneTex = 0;
        int width = 1, height = 1;
        float seconds = 0.0f;
    };
    void Prepare(const VfxSystemComponent& c); // Compiles shaders and loads textures before they are first seen
    void Draw(const View& v, std::vector<Item>& items, const Simulator& sim, AnimationManager* anim);

private:
    struct Instance { glm::vec4 posAge, velSeed, rotFrame, color, scaleDissolve; };
    struct StripVertex { glm::vec3 pos; glm::vec2 uv; glm::vec4 color; glm::vec3 ageDissolveSeed, side; };
    struct Mesh { GLuint vao = 0, vbo = 0, ebo = 0; GLsizei indices = 0; };
    struct Custom { Shader shaders[2]; bool tried[2]{}; std::filesystem::path file; std::filesystem::file_time_type modified{}; };

    const Shader* Program(const VfxEmitterConfig& e, bool strip);
    const Shader& BuiltIn(bool strip, bool lit);
    GLuint Texture(const std::string& path, bool color);
    const Mesh& GetMesh(const std::string& path, const Simulator& sim, AnimationManager* anim);
    void WatchCustomShaders(); // Files that changed on disk
    void BindFallbacks(const View& v);
    void CopyScene(const View& v);

    void DrawLayer(const View& v, const System& s, const Layer& l, const VfxSystemComponent& c, const Simulator& sim, AnimationManager* anim);
    void SetMaterial(const Shader& p, const View& v, const System& s, const Layer& l, const VfxSystemComponent& c);
    int BuildInstances(const View& v, const Layer& l, const VfxSystemComponent& c);
    void BuildRibbon(const View& v, const System& s, const Layer& l, const VfxSystemComponent& c);
    void BuildBeams(const View& v, const System& s, const Layer& l, const VfxSystemComponent& c);
    void AddBolt(const View& v, const System& s, const Layer& l, float seed, float age01, const glm::vec4& color, float width, float dissolve);
    void AddStrip(const glm::vec3& eye, const glm::vec3* points, int count, float width, float widthEnd, const glm::vec4& color, float age01, float dissolve, float seed, float unit); // `unit` studs are 1 in the texture
    void Pair(const glm::vec3& pos, const glm::vec3& side, float u, const glm::vec4& color, const glm::vec3& ageDissolveSeed);
    void BreakStrip(const glm::vec3& next);

    Shader m_programs[2][2]; // [strip][lit]
    bool m_started[2][2]{};
    std::unordered_map<std::string, Custom> m_custom;
    std::unordered_map<std::string, GLuint> m_textures;
    std::unordered_map<std::string, Mesh> m_meshes;
    GLuint m_white = 0, m_sceneCopy = 0, m_fallbackCube = 0;
    int m_sceneW = 0, m_sceneH = 0, m_sceneCopies = 0;
    bool m_sceneDirty = true;
    GLuint m_instanceVbo = 0, m_stripVao = 0, m_stripVbo = 0, m_stripEbo = 0;
    int m_stripQuads = 0;
    std::chrono::steady_clock::time_point m_nextWatch{};

    std::vector<Instance> m_instances, m_sorted;
    std::vector<std::pair<float, int>> m_order;
    std::vector<StripVertex> m_strip;
    std::vector<std::pair<float, Item>> m_items;
};

} // namespace velvet::vfx

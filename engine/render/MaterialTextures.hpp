#pragma once

#include <unordered_map>

#include "engine/ecs/Materials.hpp"
#include "engine/render/Shader.hpp"

namespace velvet {

// The close-up look of each material: two tiling textures made on the graphics card the first
// time a scene shows the material, so nothing has to be downloaded and unused ones cost nothing.
//   relief: R brightness (0.5 = as the Part's color), G how much of the second color (mortar,
//           moss, rust...), B warmer or cooler, A height
//   detail: RG normal, B roughness (0.5 = as the Part's), A how open the spot is
class MaterialTextures {
public:
    struct Set {
        GLuint relief = 0, detail = 0;
        glm::vec2 tile{1.0f}; // Meters until it repeats
        float depth = 0.0f;   // Meters from the lowest to the highest point
    };

    void Shutdown();

    // Empty for materials without one. Changes the bound framebuffer, viewport and unit 0 when it
    // has to make something; SceneRenderer asks before it draws anything.
    const Set& Get(MaterialPattern pattern, int size);

private:
    void Make(Set& set, MaterialPattern pattern, int size);
    std::unordered_map<int, Set> m_sets;
    Shader m_shape, m_finish;
    int m_size = 0;
};

} // namespace velvet

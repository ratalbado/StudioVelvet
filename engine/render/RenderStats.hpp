#pragma once

namespace velvet {

// What the last frame cost. Shown by the F3 profiler. Only the main thread touches it.
struct RenderStats {
    float cullMs = 0.0f;
    int drawCalls = 0;
    int instancedBatches = 0; // Draw calls that drew more than one object
    int visibleObjects = 0;
    int culledObjects = 0;
    long long triangles = 0;
    int activeLights = 0;
    int activeParticles = 0;

    void Reset() { *this = RenderStats{}; }
    void Draw(long long triangleCount, int instances = 1) {
        ++drawCalls;
        if (instances > 1) ++instancedBatches;
        triangles += triangleCount * instances;
    }
};

inline RenderStats& FrameStats() {
    static RenderStats stats;
    return stats;
}

} // namespace velvet

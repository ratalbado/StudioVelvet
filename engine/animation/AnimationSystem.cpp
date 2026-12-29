#include "engine/animation/AnimationSystem.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <unordered_map>
#include <unordered_set>

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/offline/skeleton_builder.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/blending_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/containers/vector.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/soa_transform.h>
#include <ozz/base/maths/transform.h>
#include <ozz/base/memory/unique_ptr.h>
#include <ozz/base/span.h>

#include "engine/core/Log.hpp"
#include "engine/project/Project.hpp"
#include "engine/render/SceneRenderer.hpp"
#include "engine/render/TextureFilter.hpp"

namespace velvet {

namespace {

struct SkinnedVertex {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv{0.0f};
    glm::vec4 joints{0.0f};
    glm::vec4 weights{1.0f, 0.0f, 0.0f, 0.0f};
};

struct OzzClip {
    std::string name;
    ozz::unique_ptr<ozz::animation::Animation> anim;
};

struct SkinnedMeshAsset {
    std::string path;
    GLuint  vao        = 0;
    GLuint  vbo        = 0;
    GLuint  ebo        = 0;
    GLuint  albedoTex  = 0;
    GLsizei indexCount = 0;
    bool    isSkinned  = false;

    glm::vec3 aabbCenter{0.0f};
    glm::vec3 aabbHalfExtents{0.5f};
    std::vector<glm::vec3> colliderVertices;

    // CPU-side copy for 3D Mesh VFX particles & MeshSurface spawning
    std::vector<glm::vec3> cpuPositions;
    std::vector<glm::vec3> cpuNormals;
    std::vector<glm::vec2> cpuUvs;
    std::vector<uint32_t>  cpuIndices;

    ozz::unique_ptr<ozz::animation::Skeleton> skeleton;
    std::vector<OzzClip> clips;
    std::unordered_map<std::string, size_t> clipLookup;

    std::vector<int> skinToOzzJoint;
    std::vector<glm::mat4> inverseBindMatrices;

    void DestroyGpu() {
        if (albedoTex && glDeleteTextures)     { glDeleteTextures(1, &albedoTex); albedoTex = 0; }
        if (ebo       && glDeleteBuffers)      { glDeleteBuffers(1, &ebo); ebo = 0; }
        if (vbo       && glDeleteBuffers)      { glDeleteBuffers(1, &vbo); vbo = 0; }
        if (vao       && glDeleteVertexArrays) { glDeleteVertexArrays(1, &vao); vao = 0; }
    }

    ~SkinnedMeshAsset() { DestroyGpu(); }
};

struct AnimatorRuntime {
    std::string boundMeshPath;
    std::shared_ptr<SkinnedMeshAsset> asset;
    ozz::animation::SamplingJob::Context ctxA;
    ozz::animation::SamplingJob::Context ctxB;
    ozz::vector<ozz::math::SoaTransform> localsA;
    ozz::vector<ozz::math::SoaTransform> localsB;
    ozz::vector<ozz::math::SoaTransform> blendedLocals;
    ozz::vector<ozz::math::Float4x4>     modelMatrices;
    std::vector<glm::mat4>               glmModels;
    std::vector<uint8_t>                 subtreeMark;
    std::array<glm::mat4, AnimationManager::kMaxBones> boneMatrices{};
    int boneCount = 0;

    AnimatorRuntime() {
        boneMatrices.fill(glm::mat4(1.0f));
    }

    void EnsureBuffers(const SkinnedMeshAsset& asset) {
        if (boundMeshPath == asset.path && asset.skeleton &&
            static_cast<int>(modelMatrices.size()) == asset.skeleton->num_joints()) {
            return;
        }
        boundMeshPath = asset.path;
        boneMatrices.fill(glm::mat4(1.0f));
        if (!asset.skeleton) {
            boneCount = 0;
            return;
        }
        int numJoints = asset.skeleton->num_joints();
        int numSoa    = asset.skeleton->num_soa_joints();
        ctxA.Resize(numJoints);
        ctxB.Resize(numJoints);
        localsA.resize(numSoa);
        localsB.resize(numSoa);
        blendedLocals.resize(numSoa);
        modelMatrices.resize(numJoints);
        glmModels.resize(numJoints, glm::mat4(1.0f));
        subtreeMark.resize(numJoints, 0);
        boneCount = std::min(static_cast<int>(asset.skinToOzzJoint.size()), AnimationManager::kMaxBones);
    }
};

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

std::string_view StripBoneIndexSuffix(std::string_view name) {
    return name.substr(0, name.rfind('#'));
}

glm::mat4 OzzToGlm(const ozz::math::Float4x4& m) {
    glm::mat4 out;
    for (int c = 0; c < 4; ++c) {
        ozz::math::StorePtrU(m.cols[c], &out[c][0]);
    }
    return out;
}

ozz::math::Float4x4 GlmToOzz(const glm::mat4& m) {
    ozz::math::Float4x4 out;
    for (int c = 0; c < 4; ++c) {
        out.cols[c] = ozz::math::simd_float4::LoadPtrU(&m[c][0]);
    }
    return out;
}

float DampExp(float cur, float target, float rate, float dt) {
    if (dt <= 0.0f || rate <= 0.0f) return target;
    return target + (cur - target) * std::exp(-rate * dt);
}

glm::quat QuatFromTo(const glm::vec3& fromRaw, const glm::vec3& toRaw) {
    const float fl = glm::length(fromRaw);
    const float tl = glm::length(toRaw);
    if (fl < 1e-6f || tl < 1e-6f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    const glm::vec3 from = fromRaw / fl;
    const glm::vec3 to   = toRaw / tl;
    const float d = glm::dot(from, to);
    if (d > 0.999999f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    if (d < -0.999999f) {
        glm::vec3 perp = glm::cross(from, glm::vec3(1.0f, 0.0f, 0.0f));
        if (glm::length(perp) < 1e-4f) perp = glm::cross(from, glm::vec3(0.0f, 0.0f, 1.0f));
        return glm::angleAxis(3.14159265358979323846f, glm::normalize(perp));
    }
    const glm::vec3 c = glm::cross(from, to);
    return glm::normalize(glm::quat(1.0f + d, c.x, c.y, c.z));
}

glm::vec3 ClampNormalTilt(glm::vec3 n, float maxTiltRad) {
    const float len = glm::length(n);
    if (len < 1e-6f) return glm::vec3(0.0f, 1.0f, 0.0f);
    n /= len;
    if (n.y < 0.0f) n = -n;
    const float minY = std::cos(std::clamp(maxTiltRad, 0.0f, 1.45f));
    if (n.y < minY) {
        const glm::vec2 h(n.x, n.z);
        const float hl = glm::length(h);
        const float maxH = std::sqrt(std::max(0.0f, 1.0f - minY * minY));
        if (hl > 1e-6f) {
            n.x = h.x * (maxH / hl);
            n.z = h.y * (maxH / hl);
            n.y = minY;
        } else {
            return glm::vec3(0.0f, 1.0f, 0.0f);
        }
    }
    return glm::normalize(n);
}

void ApplyRigidDeltaToSubtree(
    std::vector<glm::mat4>& M,
    std::vector<uint8_t>& marked,
    ozz::span<const int16_t> parents,
    int rootIdx,
    const glm::mat4& delta
) {
    const int n = static_cast<int>(M.size());
    if (rootIdx < 0 || rootIdx >= n) return;
    std::fill(marked.begin(), marked.end(), uint8_t{0});
    marked[rootIdx] = 1;
    M[rootIdx] = delta * M[rootIdx];
    for (int j = rootIdx + 1; j < n; ++j) {
        const int16_t p = parents[j];
        if (p >= 0 && marked[p]) {
            marked[j] = 1;
            M[j] = delta * M[j];
        }
    }
}

void TranslateSubtree(
    std::vector<glm::mat4>& M,
    std::vector<uint8_t>& marked,
    ozz::span<const int16_t> parents,
    int rootIdx,
    const glm::vec3& offsetM
) {
    const int n = static_cast<int>(M.size());
    if (rootIdx < 0 || rootIdx >= n) return;
    std::fill(marked.begin(), marked.end(), uint8_t{0});
    marked[rootIdx] = 1;
    const glm::vec4 d(offsetM, 0.0f);
    M[rootIdx][3] += d;
    for (int j = rootIdx + 1; j < n; ++j) {
        const int16_t p = parents[j];
        if (p >= 0 && marked[p]) {
            marked[j] = 1;
            M[j][3] += d;
        }
    }
}

int FindJointIndex(const ozz::animation::Skeleton& skel, std::string_view name) {
    if (name.empty()) return -1;
    const auto names = skel.joint_names();
    const int n = skel.num_joints();
    for (int i = 0; i < n; ++i) {
        const std::string_view jn = names[i];
        if (jn == name || StripBoneIndexSuffix(jn) == name) return i;
    }
    return -1;
}

struct FootIKLegState {
    int hipIdx  = -1;
    int kneeIdx = -1;
    int footIdx = -1;

    bool      initialized    = false;
    float     smoothedDeltaY = 0.0f;
    glm::vec3 smoothedNormal{0.0f, 1.0f, 0.0f};

    bool      isLocked    = false;
    float     lockBlend   = 0.0f;
    glm::vec2 pinXZ{0.0f};
    float     pinFootYaw  = 0.0f;
    glm::vec3 prevAnimFootW{0.0f};
    bool      hasPrevFoot = false;

    void ResetDynamic() {
        initialized    = false;
        smoothedDeltaY = 0.0f;
        smoothedNormal = glm::vec3(0.0f, 1.0f, 0.0f);
        isLocked       = false;
        lockBlend      = 0.0f;
        pinXZ          = glm::vec2(0.0f);
        pinFootYaw     = 0.0f;
        prevAnimFootW  = glm::vec3(0.0f);
        hasPrevFoot    = false;
    }
};

struct FootIKRuntimeState {
    FootIKConfig config;
    std::string  resolvedMeshPath;
    int          pelvisIdx = -1;
    std::vector<FootIKLegState> legStates;

    float targetWeight     = 1.0f;
    float effWeight        = 1.0f;
    float targetLockWeight = 1.0f;
    float effLockWeight    = 1.0f;
    float pelvisOffsetW    = 0.0f;
    bool  initialized      = false;
    glm::vec3 prevEntityPos{0.0f};

    void ResetDynamic() {
        pelvisOffsetW = 0.0f;
        initialized   = false;
        for (auto& ls : legStates) ls.ResetDynamic();
    }
};

ozz::math::Quaternion QuatFromEulerXYZ(float rx, float ry, float rz) {
    glm::quat q = glm::normalize(glm::quat(glm::vec3(rx, ry, rz)));
    return ozz::math::Quaternion(q.x, q.y, q.z, q.w);
}

ozz::math::Transform NodeToOzzTransform(const cgltf_node* node) {
    ozz::math::Transform t = ozz::math::Transform::identity();
    if (!node) return t;

    if (node->has_matrix) {
        glm::mat4 m = glm::make_mat4(node->matrix);
        glm::vec3 pos = glm::vec3(m[3]);
        float sx = glm::length(glm::vec3(m[0]));
        float sy = glm::length(glm::vec3(m[1]));
        float sz = glm::length(glm::vec3(m[2]));
        glm::mat3 r(1.0f);
        if (sx > 1e-6f && sy > 1e-6f && sz > 1e-6f) {
            r[0] = glm::vec3(m[0]) / sx;
            r[1] = glm::vec3(m[1]) / sy;
            r[2] = glm::vec3(m[2]) / sz;
        }
        glm::quat q = glm::normalize(glm::quat_cast(r));
        t.translation = ozz::math::Float3(pos.x, pos.y, pos.z);
        t.rotation    = ozz::math::Quaternion(q.x, q.y, q.z, q.w);
        t.scale       = ozz::math::Float3(sx, sy, sz);
    } else {
        if (node->has_translation) {
            t.translation = ozz::math::Float3(node->translation[0], node->translation[1], node->translation[2]);
        }
        if (node->has_rotation) {
            glm::quat q(node->rotation[3], node->rotation[0], node->rotation[1], node->rotation[2]);
            q = glm::normalize(q);
            t.rotation = ozz::math::Quaternion(q.x, q.y, q.z, q.w);
        }
        if (node->has_scale) {
            t.scale = ozz::math::Float3(node->scale[0], node->scale[1], node->scale[2]);
        }
    }
    return t;
}

void UploadSkinnedMeshToGpu(
    SkinnedMeshAsset& asset,
    const std::vector<SkinnedVertex>& vertices,
    const std::vector<uint32_t>& indices
) {
    if (vertices.empty() || indices.empty()) return;

    glm::vec3 bmin(std::numeric_limits<float>::max());
    glm::vec3 bmax(std::numeric_limits<float>::lowest());
    asset.colliderVertices.clear();
    asset.cpuPositions.resize(vertices.size());
    asset.cpuNormals.resize(vertices.size());
    asset.cpuUvs.resize(vertices.size());
    asset.cpuIndices = indices;

    const size_t step = std::max<size_t>(1, vertices.size() / 256);
    asset.colliderVertices.reserve(std::min<size_t>(vertices.size(), 256));

    for (size_t i = 0; i < vertices.size(); ++i) {
        const glm::vec3& p = vertices[i].pos;
        asset.cpuPositions[i] = p;
        asset.cpuNormals[i]   = vertices[i].normal;
        asset.cpuUvs[i]       = vertices[i].uv;
        bmin = glm::min(bmin, p);
        bmax = glm::max(bmax, p);
        if (i % step == 0) asset.colliderVertices.push_back(p);
    }
    asset.aabbCenter = (bmin + bmax) * 0.5f;
    asset.aabbHalfExtents = glm::max((bmax - bmin) * 0.5f, glm::vec3(0.05f));
    asset.indexCount = static_cast<GLsizei>(indices.size());

    if (!glGenVertexArrays) return;

    glGenVertexArrays(1, &asset.vao);
    glGenBuffers(1, &asset.vbo);
    glGenBuffers(1, &asset.ebo);

    glBindVertexArray(asset.vao);
    glBindBuffer(GL_ARRAY_BUFFER, asset.vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(vertices.size() * sizeof(SkinnedVertex)),
                 vertices.data(), GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, asset.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(indices.size() * sizeof(uint32_t)),
                 indices.data(), GL_STATIC_DRAW);

    constexpr GLsizei stride = sizeof(SkinnedVertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(SkinnedVertex, pos)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(SkinnedVertex, normal)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(SkinnedVertex, uv)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(SkinnedVertex, joints)));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(SkinnedVertex, weights)));

    glBindVertexArray(0);
}

GLuint CreateTextureFromRgba(const unsigned char* pixels, int w, int h) {
    if (!glGenTextures || !pixels || w <= 0 || h <= 0) return 0;
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glGenerateMipmap(GL_TEXTURE_2D);
    FilterSurfaceTexture();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

GLuint LoadGltfBaseColorTexture(const cgltf_data* data, const std::string& glbPath) {
    const cgltf_image* img = nullptr;
    for (cgltf_size i = 0; i < data->materials_count; ++i) {
        const auto& mat = data->materials[i];
        if (mat.has_pbr_metallic_roughness && mat.pbr_metallic_roughness.base_color_texture.texture &&
            mat.pbr_metallic_roughness.base_color_texture.texture->image) {
            img = mat.pbr_metallic_roughness.base_color_texture.texture->image;
            break;
        }
    }
    if (!img && data->images_count > 0) img = &data->images[0];
    if (!img) return 0;

    stbi_set_flip_vertically_on_load(0);
    int w = 0, h = 0, comp = 0;
    unsigned char* pixels = nullptr;

    if (img->buffer_view && img->buffer_view->buffer && img->buffer_view->buffer->data) {
        const auto* bytes = static_cast<const unsigned char*>(img->buffer_view->buffer->data) + img->buffer_view->offset;
        pixels = stbi_load_from_memory(bytes, static_cast<int>(img->buffer_view->size), &w, &h, &comp, 4);
    } else if (img->uri && std::strncmp(img->uri, "data:", 5) != 0) {
        std::filesystem::path full = std::filesystem::path(glbPath).parent_path() / img->uri;
        pixels = stbi_load(full.string().c_str(), &w, &h, &comp, 4);
    }

    if (!pixels) return 0;
    GLuint tex = CreateTextureFromRgba(pixels, w, h);
    stbi_image_free(pixels);
    return tex;
}

std::shared_ptr<SkinnedMeshAsset> LoadGltfSkinnedMesh(const std::string& path) {
    cgltf_options options{};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&options, path.c_str(), &data) != cgltf_result_success) {
        Logger::Error("Failed to parse glTF/GLB file: " + path);
        return nullptr;
    }
    if (cgltf_load_buffers(&options, data, path.c_str()) != cgltf_result_success) {
        Logger::Error("Failed to load glTF/GLB buffers: " + path);
        cgltf_free(data);
        return nullptr;
    }

    auto asset = std::make_shared<SkinnedMeshAsset>();
    asset->path = path;
    asset->albedoTex = LoadGltfBaseColorTexture(data, path);

    std::vector<SkinnedVertex> vertices;
    std::vector<uint32_t> indices;
    bool anySkinned = false;

    auto appendMesh = [&](const cgltf_mesh* mesh, const glm::mat4& nodeWorld, bool skinnedNode) {
        if (!mesh) return;
        glm::mat3 normMat = glm::mat3(glm::transpose(glm::inverse(nodeWorld)));

        for (cgltf_size p = 0; p < mesh->primitives_count; ++p) {
            const cgltf_primitive& prim = mesh->primitives[p];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor* posAcc = nullptr;
            const cgltf_accessor* normAcc = nullptr;
            const cgltf_accessor* uvAcc = nullptr;
            const cgltf_accessor* jointsAcc = nullptr;
            const cgltf_accessor* weightsAcc = nullptr;

            for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
                const auto& attr = prim.attributes[a];
                if (attr.type == cgltf_attribute_type_position) posAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_normal) normAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_texcoord && attr.index == 0) uvAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_joints && attr.index == 0) jointsAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_weights && attr.index == 0) weightsAcc = attr.data;
            }
            if (!posAcc) continue;

            bool primSkinned = skinnedNode && jointsAcc && weightsAcc;
            if (primSkinned) anySkinned = true;

            uint32_t baseVertex = static_cast<uint32_t>(vertices.size());
            vertices.resize(baseVertex + posAcc->count);

            for (cgltf_size v = 0; v < posAcc->count; ++v) {
                SkinnedVertex sv{};
                float pf[3] = {0, 0, 0};
                cgltf_accessor_read_float(posAcc, v, pf, 3);
                glm::vec3 pos(pf[0], pf[1], pf[2]);

                glm::vec3 norm(0.0f, 1.0f, 0.0f);
                if (normAcc) {
                    float nf[3] = {0, 1, 0};
                    cgltf_accessor_read_float(normAcc, v, nf, 3);
                    norm = glm::vec3(nf[0], nf[1], nf[2]);
                }

                if (!primSkinned) {
                    pos  = glm::vec3(nodeWorld * glm::vec4(pos, 1.0f));
                    norm = glm::normalize(normMat * norm);
                }

                sv.pos = pos;
                sv.normal = (glm::length(norm) > 1e-5f) ? glm::normalize(norm) : glm::vec3(0.0f, 1.0f, 0.0f);

                if (uvAcc) {
                    float uf[2] = {0, 0};
                    cgltf_accessor_read_float(uvAcc, v, uf, 2);
                    sv.uv = glm::vec2(uf[0], uf[1]);
                }

                if (primSkinned) {
                    cgltf_uint ji[4] = {0, 0, 0, 0};
                    float wf[4] = {1, 0, 0, 0};
                    cgltf_accessor_read_uint(jointsAcc, v, ji, 4);
                    cgltf_accessor_read_float(weightsAcc, v, wf, 4);
                    float sum = wf[0] + wf[1] + wf[2] + wf[3];
                    if (sum > 1e-5f) {
                        wf[0] /= sum; wf[1] /= sum; wf[2] /= sum; wf[3] /= sum;
                    } else {
                        wf[0] = 1.0f; wf[1] = wf[2] = wf[3] = 0.0f;
                    }
                    sv.joints  = glm::vec4(static_cast<float>(ji[0]), static_cast<float>(ji[1]),
                                           static_cast<float>(ji[2]), static_cast<float>(ji[3]));
                    sv.weights = glm::vec4(wf[0], wf[1], wf[2], wf[3]);
                }

                vertices[baseVertex + v] = sv;
            }

            if (prim.indices) {
                indices.reserve(indices.size() + prim.indices->count);
                for (cgltf_size idx = 0; idx < prim.indices->count; ++idx) {
                    indices.push_back(baseVertex + static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, idx)));
                }
            } else {
                for (cgltf_size idx = 0; idx < posAcc->count; ++idx) {
                    indices.push_back(baseVertex + static_cast<uint32_t>(idx));
                }
            }
        }
    };

    if (data->nodes_count > 0) {
        for (cgltf_size n = 0; n < data->nodes_count; ++n) {
            const cgltf_node* node = &data->nodes[n];
            if (!node->mesh) continue;
            cgltf_float wm[16];
            cgltf_node_transform_world(node, wm);
            appendMesh(node->mesh, glm::make_mat4(wm), node->skin != nullptr);
        }
    } else {
        for (cgltf_size m = 0; m < data->meshes_count; ++m) {
            appendMesh(&data->meshes[m], glm::mat4(1.0f), false);
        }
    }

    if (vertices.empty() || indices.empty()) {
        Logger::Error("glTF/GLB contained no triangle geometry: " + path);
        cgltf_free(data);
        return nullptr;
    }

    if (anySkinned && data->skins_count > 0) {
        const cgltf_skin* skin = &data->skins[0];
        std::unordered_set<const cgltf_node*> neededNodes;
        for (cgltf_size j = 0; j < skin->joints_count; ++j) {
            for (const cgltf_node* cur = skin->joints[j]; cur != nullptr; cur = cur->parent) {
                neededNodes.insert(cur);
            }
        }
        if (skin->skeleton) {
            for (const cgltf_node* cur = skin->skeleton; cur != nullptr; cur = cur->parent) {
                neededNodes.insert(cur);
            }
        }

        std::unordered_map<const cgltf_node*, std::string> nodeUniqueName;
        auto getUniqueName = [&](const cgltf_node* node) -> const std::string& {
            auto it = nodeUniqueName.find(node);
            if (it != nodeUniqueName.end()) return it->second;
            size_t idx = static_cast<size_t>(node - data->nodes);
            std::string base = (node->name && node->name[0]) ? node->name : "Joint";
            return nodeUniqueName[node] = base + "#" + std::to_string(idx);
        };

        ozz::animation::offline::RawSkeleton rawSkeleton;
        std::function<void(const cgltf_node*, ozz::animation::offline::RawSkeleton::Joint&)> buildJoint =
            [&](const cgltf_node* node, ozz::animation::offline::RawSkeleton::Joint& outJoint) {
                outJoint.name = getUniqueName(node).c_str();
                outJoint.transform = NodeToOzzTransform(node);
                for (cgltf_size c = 0; c < node->children_count; ++c) {
                    if (neededNodes.contains(node->children[c])) {
                        outJoint.children.emplace_back();
                        buildJoint(node->children[c], outJoint.children.back());
                    }
                }
            };

        for (cgltf_size n = 0; n < data->nodes_count; ++n) {
            const cgltf_node* node = &data->nodes[n];
            if (neededNodes.contains(node) && (!node->parent || !neededNodes.contains(node->parent))) {
                rawSkeleton.roots.emplace_back();
                buildJoint(node, rawSkeleton.roots.back());
            }
        }

        if (rawSkeleton.Validate()) {
            ozz::animation::offline::SkeletonBuilder skelBuilder;
            asset->skeleton = skelBuilder(rawSkeleton);
        }

        if (asset->skeleton) {
            asset->isSkinned = true;
            const int numOzzJoints = asset->skeleton->num_joints();

            std::unordered_map<std::string, int> nameToOzz;
            auto names = asset->skeleton->joint_names();
            for (int i = 0; i < numOzzJoints; ++i) nameToOzz[names[i]] = i;

            std::unordered_map<const cgltf_node*, int> nodeToOzz;
            std::vector<ozz::math::Transform> restTransforms(numOzzJoints, ozz::math::Transform::identity());
            for (const cgltf_node* node : neededNodes) {
                auto it = nameToOzz.find(getUniqueName(node));
                if (it != nameToOzz.end()) {
                    nodeToOzz[node] = it->second;
                    restTransforms[it->second] = NodeToOzzTransform(node);
                }
            }

            const size_t jointCount = std::min<size_t>(skin->joints_count, AnimationManager::kMaxBones);
            asset->skinToOzzJoint.resize(jointCount, 0);
            asset->inverseBindMatrices.resize(jointCount, glm::mat4(1.0f));
            for (size_t j = 0; j < jointCount; ++j) {
                auto it = nodeToOzz.find(skin->joints[j]);
                asset->skinToOzzJoint[j] = (it != nodeToOzz.end()) ? it->second : 0;
                if (skin->inverse_bind_matrices && j < skin->inverse_bind_matrices->count) {
                    float m[16];
                    cgltf_accessor_read_float(skin->inverse_bind_matrices, j, m, 16);
                    asset->inverseBindMatrices[j] = glm::make_mat4(m);
                }
            }

            ozz::animation::offline::AnimationBuilder animBuilder;
            for (cgltf_size a = 0; a < data->animations_count; ++a) {
                const cgltf_animation& gltfAnim = data->animations[a];
                ozz::animation::offline::RawAnimation rawAnim;
                rawAnim.tracks.resize(numOzzJoints);

                float maxTime = 0.0f;
                for (cgltf_size c = 0; c < gltfAnim.channels_count; ++c) {
                    const cgltf_animation_channel& ch = gltfAnim.channels[c];
                    if (!ch.target_node || !ch.sampler || !ch.sampler->input || !ch.sampler->output) continue;
                    auto it = nodeToOzz.find(ch.target_node);
                    if (it == nodeToOzz.end()) continue;

                    int ozzJoint = it->second;
                    const cgltf_accessor* inAcc  = ch.sampler->input;
                    const cgltf_accessor* outAcc = ch.sampler->output;
                    const bool cubic = (ch.sampler->interpolation == cgltf_interpolation_type_cubic_spline);
                    auto& track = rawAnim.tracks[ozzJoint];

                    for (cgltf_size k = 0; k < inAcc->count; ++k) {
                        float t = 0.0f;
                        cgltf_accessor_read_float(inAcc, k, &t, 1);
                        t = std::max(0.0f, t);
                        maxTime = std::max(maxTime, t);

                        cgltf_size valIdx = cubic ? (k * 3 + 1) : k;
                        if (valIdx >= outAcc->count) continue;

                        if (ch.target_path == cgltf_animation_path_type_translation) {
                            float v[3] = {0, 0, 0};
                            cgltf_accessor_read_float(outAcc, valIdx, v, 3);
                            track.translations.push_back({t, ozz::math::Float3(v[0], v[1], v[2])});
                        } else if (ch.target_path == cgltf_animation_path_type_rotation) {
                            float v[4] = {0, 0, 0, 1};
                            cgltf_accessor_read_float(outAcc, valIdx, v, 4);
                            float len = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2] + v[3]*v[3]);
                            ozz::math::Quaternion q = (len > 1e-6f)
                                ? ozz::math::Quaternion(v[0]/len, v[1]/len, v[2]/len, v[3]/len)
                                : ozz::math::Quaternion::identity();
                            track.rotations.push_back({t, q});
                        } else if (ch.target_path == cgltf_animation_path_type_scale) {
                            float v[3] = {1, 1, 1};
                            cgltf_accessor_read_float(outAcc, valIdx, v, 3);
                            track.scales.push_back({t, ozz::math::Float3(v[0], v[1], v[2])});
                        }
                    }
                }

                rawAnim.duration = std::max(maxTime, 1.0f / 60.0f);

                auto sanitizeKeys = [&](auto& keys, const auto& restVal) {
                    if (keys.empty()) { keys.push_back({0.0f, restVal}); return; }
                    std::sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return a.time < b.time; });
                    size_t w = 0;
                    for (size_t i = 0; i < keys.size(); ++i) {
                        keys[i].time = std::clamp(keys[i].time, 0.0f, rawAnim.duration);
                        if (w > 0 && keys[i].time <= keys[w - 1].time + 1e-5f) keys[w - 1].value = keys[i].value;
                        else keys[w++] = keys[i];
                    }
                    keys.resize(w);
                };

                for (int j = 0; j < numOzzJoints; ++j) {
                    sanitizeKeys(rawAnim.tracks[j].translations, restTransforms[j].translation);
                    sanitizeKeys(rawAnim.tracks[j].rotations,    restTransforms[j].rotation);
                    sanitizeKeys(rawAnim.tracks[j].scales,       restTransforms[j].scale);
                }

                if (rawAnim.Validate()) {
                    if (auto built = animBuilder(rawAnim)) {
                        std::string clipName = (gltfAnim.name && gltfAnim.name[0])
                            ? gltfAnim.name
                            : ("Clip_" + std::to_string(asset->clips.size()));
                        asset->clipLookup[clipName] = asset->clips.size();
                        asset->clips.push_back(OzzClip{clipName, std::move(built)});
                    }
                }
            }
        }
    }

    UploadSkinnedMeshToGpu(*asset, vertices, indices);
    cgltf_free(data);

    Logger::Info("Loaded GLB '" + path + "' (" +
                 std::to_string(asset->isSkinned ? asset->skinToOzzJoint.size() : 0) + " bones, " +
                 std::to_string(asset->clips.size()) + " ozz clips)");
    return asset;
}

void AppendSkinnedBox(
    std::vector<SkinnedVertex>& verts,
    std::vector<uint32_t>& inds,
    const glm::vec3& center,
    const glm::vec3& halfSize,
    int boneIndex
) {
    struct Face { glm::vec3 n; glm::vec3 u; glm::vec3 v; };
    const Face faces[6] = {
        {{ 0, 0, 1}, { 1, 0, 0}, {0, 1, 0}},
        {{ 0, 0,-1}, {-1, 0, 0}, {0, 1, 0}},
        {{ 1, 0, 0}, { 0, 0,-1}, {0, 1, 0}},
        {{-1, 0, 0}, { 0, 0, 1}, {0, 1, 0}},
        {{ 0, 1, 0}, { 1, 0, 0}, {0, 0,-1}},
        {{ 0,-1, 0}, { 1, 0, 0}, {0, 0, 1}},
    };
    const glm::vec2 uvs[4] = {{0,0}, {1,0}, {1,1}, {0,1}};
    const glm::vec2 signs[4] = {{-1,-1}, {1,-1}, {1,1}, {-1,1}};

    for (const auto& f : faces) {
        uint32_t base = static_cast<uint32_t>(verts.size());
        for (int i = 0; i < 4; ++i) {
            glm::vec3 corner = f.n + f.u * signs[i].x + f.v * signs[i].y;
            SkinnedVertex sv{};
            sv.pos = center + corner * halfSize;
            sv.normal = f.n;
            sv.uv = uvs[i];
            sv.joints = glm::vec4(static_cast<float>(boneIndex), 0.0f, 0.0f, 0.0f);
            sv.weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
            verts.push_back(sv);
        }
        inds.insert(inds.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
}

// Built-in 8-bone Anime Knight rig (includes "WeaponTip" socket bone at sword blade tip!)
std::shared_ptr<SkinnedMeshAsset> CreateProceduralHero() {
    auto asset = std::make_shared<SkinnedMeshAsset>();
    asset->path = "__procedural_hero__";
    asset->isSkinned = true;

    ozz::animation::offline::RawSkeleton rawSkel;
    rawSkel.roots.resize(1);
    auto& root = rawSkel.roots[0];
    root.name = "Root";
    root.transform.translation = ozz::math::Float3(0.0f, 0.95f, 0.0f);

    root.children.resize(3);
    auto& torso = root.children[0];
    torso.name = "Torso";
    torso.transform.translation = ozz::math::Float3(0.0f, 0.45f, 0.0f);

    torso.children.resize(3);
    auto& head = torso.children[0];
    head.name = "Head";
    head.transform.translation = ozz::math::Float3(0.0f, 0.58f, 0.0f);

    auto& leftArm = torso.children[1];
    leftArm.name = "LeftArm";
    leftArm.transform.translation = ozz::math::Float3(-0.56f, 0.28f, 0.0f);

    auto& rightArm = torso.children[2];
    rightArm.name = "RightArm";
    rightArm.transform.translation = ozz::math::Float3(0.56f, 0.28f, 0.0f);

    // Phase 4C WeaponTip socket bone at the tip of the hero's anime blade!
    rightArm.children.resize(1);
    auto& weaponTip = rightArm.children[0];
    weaponTip.name = "WeaponTip";
    weaponTip.transform.translation = ozz::math::Float3(0.02f, -0.73f, 1.48f);

    auto& leftLeg = root.children[1];
    leftLeg.name = "LeftLeg";
    leftLeg.transform.translation = ozz::math::Float3(-0.22f, -0.05f, 0.0f);

    auto& rightLeg = root.children[2];
    rightLeg.name = "RightLeg";
    rightLeg.transform.translation = ozz::math::Float3(0.22f, -0.05f, 0.0f);

    ozz::animation::offline::SkeletonBuilder skelBuilder;
    asset->skeleton = skelBuilder(rawSkel);

    const int nJoints = asset->skeleton->num_joints(); // 8 joints
    std::unordered_map<std::string, int> jIdx;
    for (int i = 0; i < nJoints; ++i) {
        jIdx[asset->skeleton->joint_names()[i]] = i;
    }

    const glm::vec3 bindWorld[8] = {
        { 0.00f, 0.95f, 0.00f}, // 0 Root
        { 0.00f, 1.40f, 0.00f}, // 1 Torso
        { 0.00f, 1.98f, 0.00f}, // 2 Head
        {-0.56f, 1.68f, 0.00f}, // 3 LeftArm
        { 0.56f, 1.68f, 0.00f}, // 4 RightArm
        {-0.22f, 0.90f, 0.00f}, // 5 LeftLeg
        { 0.22f, 0.90f, 0.00f}, // 6 RightLeg
        { 0.58f, 0.95f, 1.48f}, // 7 WeaponTip
    };
    const char* order[8] = {"Root", "Torso", "Head", "LeftArm", "RightArm", "LeftLeg", "RightLeg", "WeaponTip"};
    asset->skinToOzzJoint.resize(8);
    asset->inverseBindMatrices.resize(8);
    for (int i = 0; i < 8; ++i) {
        asset->skinToOzzJoint[i] = jIdx[order[i]];
        asset->inverseBindMatrices[i] = glm::translate(glm::mat4(1.0f), -bindWorld[i]);
    }

    std::vector<SkinnedVertex> verts;
    std::vector<uint32_t> inds;
    AppendSkinnedBox(verts, inds, { 0.00f, 0.98f, 0.00f}, {0.36f, 0.16f, 0.24f}, 0);
    AppendSkinnedBox(verts, inds, { 0.00f, 1.42f, 0.00f}, {0.42f, 0.36f, 0.26f}, 1);
    AppendSkinnedBox(verts, inds, { 0.00f, 2.08f, 0.00f}, {0.32f, 0.32f, 0.32f}, 2);
    AppendSkinnedBox(verts, inds, {-0.58f, 1.38f, 0.00f}, {0.14f, 0.42f, 0.14f}, 3);
    AppendSkinnedBox(verts, inds, { 0.58f, 1.38f, 0.00f}, {0.14f, 0.42f, 0.14f}, 4);
    AppendSkinnedBox(verts, inds, { 0.58f, 0.95f, 0.72f}, {0.06f, 0.08f, 0.78f}, 4);
    AppendSkinnedBox(verts, inds, {-0.22f, 0.45f, 0.00f}, {0.15f, 0.45f, 0.16f}, 5);
    AppendSkinnedBox(verts, inds, { 0.22f, 0.45f, 0.00f}, {0.15f, 0.45f, 0.16f}, 6);

    const uint32_t whitePix = 0xFFFFFFFFu;
    asset->albedoTex = CreateTextureFromRgba(reinterpret_cast<const unsigned char*>(&whitePix), 1, 1);

    const ozz::math::Float3 restPos[8] = {
        {0.0f, 0.95f, 0.0f}, {0.0f, 0.45f, 0.0f}, {0.0f, 0.58f, 0.0f},
        {-0.56f, 0.28f, 0.0f}, {0.56f, 0.28f, 0.0f}, {-0.22f, -0.05f, 0.0f},
        {0.22f, -0.05f, 0.0f}, {0.02f, -0.73f, 1.48f}
    };
    auto makeClip = [&](const std::string& name, float duration, auto fillFn) {
        ozz::animation::offline::RawAnimation raw;
        raw.duration = duration;
        raw.tracks.resize(nJoints);
        for (int i = 0; i < 8; ++i) {
            int oi = asset->skinToOzzJoint[i];
            raw.tracks[oi].translations.push_back({0.0f, restPos[i]});
            raw.tracks[oi].rotations.push_back({0.0f, ozz::math::Quaternion::identity()});
            raw.tracks[oi].scales.push_back({0.0f, ozz::math::Float3(1, 1, 1)});
        }
        fillFn(raw);
        ozz::animation::offline::AnimationBuilder builder;
        if (raw.Validate()) {
            if (auto built = builder(raw)) {
                asset->clipLookup[name] = asset->clips.size();
                asset->clips.push_back(OzzClip{name, std::move(built)});
            }
        }
    };

    makeClip("Idle", 2.0f, [&](ozz::animation::offline::RawAnimation& raw) {
        int r = asset->skinToOzzJoint[0], t = asset->skinToOzzJoint[1],
            h = asset->skinToOzzJoint[2], la = asset->skinToOzzJoint[3], ra = asset->skinToOzzJoint[4];
        raw.tracks[r].translations = {{0.0f, {0, 0.95f, 0}}, {1.0f, {0, 1.01f, 0}}, {2.0f, {0, 0.95f, 0}}};
        raw.tracks[t].rotations = {
            {0.0f, QuatFromEulerXYZ(0.02f, -0.06f, 0)},
            {1.0f, QuatFromEulerXYZ(-0.04f, 0.06f, 0)},
            {2.0f, QuatFromEulerXYZ(0.02f, -0.06f, 0)}
        };
        raw.tracks[h].rotations = {
            {0.0f, QuatFromEulerXYZ(0.03f, 0.05f, 0)},
            {1.0f, QuatFromEulerXYZ(-0.04f, -0.05f, 0)},
            {2.0f, QuatFromEulerXYZ(0.03f, 0.05f, 0)}
        };
        raw.tracks[la].rotations = {
            {0.0f, QuatFromEulerXYZ(0.10f, 0, -0.14f)},
            {1.0f, QuatFromEulerXYZ(-0.08f, 0, -0.22f)},
            {2.0f, QuatFromEulerXYZ(0.10f, 0, -0.14f)}
        };
        raw.tracks[ra].rotations = {
            {0.0f, QuatFromEulerXYZ(-0.18f, 0, 0.16f)},
            {1.0f, QuatFromEulerXYZ(-0.30f, 0, 0.24f)},
            {2.0f, QuatFromEulerXYZ(-0.18f, 0, 0.16f)}
        };
    });

    makeClip("Run", 0.72f, [&](ozz::animation::offline::RawAnimation& raw) {
        int r = asset->skinToOzzJoint[0], t = asset->skinToOzzJoint[1],
            la = asset->skinToOzzJoint[3], ra = asset->skinToOzzJoint[4],
            ll = asset->skinToOzzJoint[5], rl = asset->skinToOzzJoint[6];
        raw.tracks[r].translations = {
            {0.00f, {0, 0.92f, 0}}, {0.18f, {0, 1.12f, 0}},
            {0.36f, {0, 0.92f, 0}}, {0.54f, {0, 1.12f, 0}}, {0.72f, {0, 0.92f, 0}}
        };
        raw.tracks[t].rotations = {
            {0.00f, QuatFromEulerXYZ(0.28f,  0.18f, 0)},
            {0.36f, QuatFromEulerXYZ(0.28f, -0.18f, 0)},
            {0.72f, QuatFromEulerXYZ(0.28f,  0.18f, 0)}
        };
        raw.tracks[la].rotations = {
            {0.00f, QuatFromEulerXYZ(-0.95f, 0, -0.15f)},
            {0.36f, QuatFromEulerXYZ( 0.85f, 0, -0.15f)},
            {0.72f, QuatFromEulerXYZ(-0.95f, 0, -0.15f)}
        };
        raw.tracks[ra].rotations = {
            {0.00f, QuatFromEulerXYZ( 0.70f, 0, 0.18f)},
            {0.36f, QuatFromEulerXYZ(-0.85f, 0, 0.18f)},
            {0.72f, QuatFromEulerXYZ( 0.70f, 0, 0.18f)}
        };
        raw.tracks[ll].rotations = {
            {0.00f, QuatFromEulerXYZ( 0.85f, 0, 0)},
            {0.36f, QuatFromEulerXYZ(-0.85f, 0, 0)},
            {0.72f, QuatFromEulerXYZ( 0.85f, 0, 0)}
        };
        raw.tracks[rl].rotations = {
            {0.00f, QuatFromEulerXYZ(-0.85f, 0, 0)},
            {0.36f, QuatFromEulerXYZ( 0.85f, 0, 0)},
            {0.72f, QuatFromEulerXYZ(-0.85f, 0, 0)}
        };
    });

    makeClip("Attack", 0.90f, [&](ozz::animation::offline::RawAnimation& raw) {
        int t = asset->skinToOzzJoint[1], la = asset->skinToOzzJoint[3], ra = asset->skinToOzzJoint[4];
        raw.tracks[t].rotations = {
            {0.00f, QuatFromEulerXYZ( 0.00f,  0.00f, 0)},
            {0.25f, QuatFromEulerXYZ(-0.22f, -0.75f, 0)},
            {0.44f, QuatFromEulerXYZ( 0.32f,  0.85f, 0)},
            {0.68f, QuatFromEulerXYZ( 0.20f,  0.65f, 0)},
            {0.90f, QuatFromEulerXYZ( 0.00f,  0.00f, 0)}
        };
        raw.tracks[ra].rotations = {
            {0.00f, QuatFromEulerXYZ(-0.20f, 0.0f,  0.18f)},
            {0.25f, QuatFromEulerXYZ(-2.35f, 0.0f,  0.55f)},
            {0.44f, QuatFromEulerXYZ( 0.75f, 0.0f, -0.55f)},
            {0.68f, QuatFromEulerXYZ( 0.55f, 0.0f, -0.35f)},
            {0.90f, QuatFromEulerXYZ(-0.20f, 0.0f,  0.18f)}
        };
        raw.tracks[la].rotations = {
            {0.00f, QuatFromEulerXYZ( 0.10f, 0, -0.15f)},
            {0.25f, QuatFromEulerXYZ(-0.55f, 0, -0.45f)},
            {0.44f, QuatFromEulerXYZ( 0.65f, 0, -0.60f)},
            {0.90f, QuatFromEulerXYZ( 0.10f, 0, -0.15f)}
        };
    });

    UploadSkinnedMeshToGpu(*asset, verts, inds);
    return asset;
}

const OzzClip* FindClip(const SkinnedMeshAsset& asset, const std::string& name) {
    if (asset.clips.empty()) return nullptr;
    auto it = asset.clipLookup.find(name);
    return (it != asset.clipLookup.end()) ? &asset.clips[it->second] : nullptr;
}

void AdvanceClipTime(float& time, float dt, float speed, float duration, bool looped, bool& playingFlag) {
    if (duration <= 1e-5f) { time = 0.0f; return; }
    time += dt * speed;
    if (looped) {
        time = std::fmod(time, duration);
        if (time < 0.0f) time += duration;
    } else {
        if (time >= duration) { time = duration; playingFlag = false; }
        else if (time < 0.0f) { time = 0.0f; playingFlag = false; }
    }
}

} // namespace

struct AnimationManager::Impl {
    std::unordered_map<std::string, std::shared_ptr<SkinnedMeshAsset>> cache;
    std::unordered_map<WorldEntityKey, std::unique_ptr<AnimatorRuntime>, WorldEntityKeyHash> runtimes;
    std::unordered_map<WorldEntityKey, FootIKRuntimeState, WorldEntityKeyHash> footIK;

    void SolveFootIK(
        World& world, entt::entity e, const SkinnedMeshAsset& asset,
        AnimatorRuntime& rt, FootIKRuntimeState& state, float dt, const PhysicsWorld& physics
    );

    std::shared_ptr<SkinnedMeshAsset> GetOrLoad(const std::string& path) {
        if (path.empty()) return nullptr;
        const std::string resolved = (path == "__procedural_hero__")
            ? path : ResolveAssetPath(path, AssetKind::Model);
        auto it = cache.find(resolved);
        if (it != cache.end()) return it->second;

        std::shared_ptr<SkinnedMeshAsset> asset =
            (resolved == "__procedural_hero__") ? CreateProceduralHero() : LoadGltfSkinnedMesh(resolved);
        cache[resolved] = asset;
        return asset;
    }

    const AnimatorRuntime* Posed(const World& world, entt::entity e) const;

    AnimatorRuntime& GetOrCreateRuntime(const World& world, entt::entity e) {
        WorldEntityKey key{&world, e};
        auto& ptr = runtimes[key];
        if (!ptr) ptr = std::make_unique<AnimatorRuntime>();
        return *ptr;
    }
};

AnimationManager::AnimationManager() : m_impl(std::make_unique<Impl>()) {}
AnimationManager::~AnimationManager() { Shutdown(); }

void AnimationManager::Shutdown() {
    if (!m_impl) return;
    m_impl->footIK.clear();
    m_impl->runtimes.clear();
    m_impl->cache.clear();
}

bool AnimationManager::PreloadMesh(const std::string& path) { return m_impl->GetOrLoad(path) != nullptr; }

void AnimationManager::ReloadMesh(const std::string& path) {
    m_impl->cache.erase(path);
    // Pose buffers were sized for the old skeleton
    std::erase_if(m_impl->runtimes, [&](const auto& entry) { return entry.second && entry.second->boundMeshPath == path; });
    m_impl->GetOrLoad(path);
}

void AnimationManager::ClearWorldRuntime(const World* world) {
    for (auto it = m_impl->runtimes.begin(); it != m_impl->runtimes.end(); ) {
        if (it->first.world == world) it = m_impl->runtimes.erase(it);
        else ++it;
    }
    for (auto it = m_impl->footIK.begin(); it != m_impl->footIK.end(); ) {
        if (it->first.world == world) it = m_impl->footIK.erase(it);
        else ++it;
    }
}

void AnimationManager::ResetWorldPlayback(World& world) {
    for (auto it = m_impl->runtimes.begin(); it != m_impl->runtimes.end(); ) {
        if (it->first.world == &world) it = m_impl->runtimes.erase(it);
        else ++it;
    }
    for (auto& [key, state] : m_impl->footIK) {
        if (key.world == &world) state.ResetDynamic();
    }
    auto view = world.Registry().view<AnimatorComponent>();
    for (entt::entity e : view) {
        auto& anim = view.get<AnimatorComponent>(e);
        anim.currentTime = 0.0f;
        anim.prevClip.clear();
        anim.prevTime = 0.0f;
        anim.fadeElapsed = 0.0f;
        anim.fadeDuration = 0.0f;
        anim.fadingToRest = false;
    }
}

void AnimationManager::SetFootIK(World& world, entt::entity e, const FootIKConfig& config) {
    if (!world.IsValid(e)) return;
    auto& state = m_impl->footIK[WorldEntityKey{&world, e}];
    const float prevW = state.targetWeight;
    const float prevLW = state.targetLockWeight;
    state.config = config;
    state.resolvedMeshPath.clear();
    state.pelvisIdx = -1;
    state.legStates.assign(config.legs.size(), FootIKLegState{});
    state.targetWeight = prevW;
    state.targetLockWeight = prevLW;
    state.ResetDynamic();
}

void AnimationManager::ClearFootIK(World& world, entt::entity e) {
    m_impl->footIK.erase(WorldEntityKey{&world, e});
}

void AnimationManager::SetFootIKWeight(World& world, entt::entity e, float weight, float lockWeight) {
    auto it = m_impl->footIK.find(WorldEntityKey{&world, e});
    if (it == m_impl->footIK.end()) return;
    it->second.targetWeight = std::clamp(weight, 0.0f, 1.0f);
    if (lockWeight >= 0.0f) {
        it->second.targetLockWeight = std::clamp(lockWeight, 0.0f, 1.0f);
    }
}

void AnimationManager::PlayAnimation(
    World& world, entt::entity e, const std::string& clipName, float fadeTime, float speed, bool looped
) {
    if (!world.IsValid(e)) return;
    auto* anim = world.Registry().try_get<AnimatorComponent>(e);
    if (!anim) return;

    if (!anim->currentClip.empty() && anim->currentClip != clipName && fadeTime > 0.001f) {
        anim->prevClip     = anim->currentClip;
        anim->prevTime     = anim->currentTime;
        anim->prevLooped   = anim->looped;
        anim->fadeElapsed  = 0.0f;
        anim->fadeDuration = fadeTime;
    } else {
        anim->prevClip.clear();
        anim->fadeElapsed  = 0.0f;
        anim->fadeDuration = 0.0f;
    }
    anim->currentClip  = clipName;
    anim->currentTime  = 0.0f;
    anim->speed        = speed;
    anim->looped       = looped;
    anim->playing      = true;
    anim->fadingToRest = false;
}

void AnimationManager::StopAnimation(World& world, entt::entity e, float fadeTime) {
    if (!world.IsValid(e)) return;
    auto* anim = world.Registry().try_get<AnimatorComponent>(e);
    if (!anim) return;

    if (fadeTime > 0.001f && !anim->currentClip.empty()) {
        anim->prevClip     = anim->currentClip;
        anim->prevTime     = anim->currentTime;
        anim->prevLooped   = anim->looped;
        anim->fadeElapsed  = 0.0f;
        anim->fadeDuration = fadeTime;
        anim->fadingToRest = true;
    } else {
        anim->prevClip.clear();
        anim->fadeElapsed  = 0.0f;
        anim->fadeDuration = 0.0f;
        anim->fadingToRest = false;
    }
    anim->currentClip.clear();
    anim->playing = false;
}

void AnimationManager::SetAnimationSpeed(World& world, entt::entity e, float speed) {
    if (!world.IsValid(e)) return;
    if (auto* anim = world.Registry().try_get<AnimatorComponent>(e)) anim->speed = speed;
}

std::vector<std::string> AnimationManager::GetAnimations(const World& world, entt::entity e) {
    std::vector<std::string> names;
    if (!world.IsValid(e)) return names;
    const auto* mp = world.Registry().try_get<MeshPartComponent>(e);
    if (!mp) return names;
    auto asset = m_impl->GetOrLoad(mp->meshPath);
    if (!asset) return names;
    names.reserve(asset->clips.size());
    for (const auto& c : asset->clips) names.push_back(c.name);
    return names;
}

bool AnimationManager::GetBoneWorldMatrix(World& world, entt::entity e, std::string_view boneName, glm::mat4& outWorld) {
    if (!world.IsValid(e) || boneName.empty()) return false;
    const auto* mp = world.Registry().try_get<MeshPartComponent>(e);
    const auto* tr = world.Registry().try_get<TransformComponent>(e);
    if (!mp || !tr) return false;
    return GetPosedBone(world, e, FindPosedBone(world, e, boneName), outWorld);
}

const AnimatorRuntime* AnimationManager::Impl::Posed(const World& world, entt::entity e) const {
    const auto it = runtimes.find(WorldEntityKey{&world, e});
    if (it == runtimes.end() || !it->second->asset || !it->second->asset->skeleton || it->second->modelMatrices.empty()) return nullptr;
    return it->second.get();
}

int AnimationManager::GetPosedBoneCount(const World& world, entt::entity e) const {
    const AnimatorRuntime* rt = m_impl->Posed(world, e);
    return rt ? rt->asset->skeleton->num_joints() : 0;
}

int AnimationManager::FindPosedBone(const World& world, entt::entity e, std::string_view boneName) const {
    const AnimatorRuntime* rt = m_impl->Posed(world, e);
    if (!rt) return -1;
    const auto names = rt->asset->skeleton->joint_names();
    for (int i = 0; i < rt->asset->skeleton->num_joints(); ++i) {
        const std::string_view name = names[i];
        if (name == boneName || StripBoneIndexSuffix(name) == boneName) return i;
    }
    return -1;
}

bool AnimationManager::GetPosedBone(World& world, entt::entity e, int bone, glm::mat4& outWorld, int* parent) {
    const AnimatorRuntime* rt = m_impl->Posed(world, e);
    const auto* tr = rt && world.IsValid(e) ? world.Registry().try_get<TransformComponent>(e) : nullptr;
    if (!tr || bone < 0 || bone >= static_cast<int>(rt->modelMatrices.size())) return false;
    outWorld = world.GetWorldMatrix(e) * glm::scale(glm::mat4(1.0f), tr->size) * OzzToGlm(rt->modelMatrices[bone]);
    if (parent) *parent = rt->asset->skeleton->joint_parents()[bone];
    return true;
}

std::vector<std::string> AnimationManager::GetBoneNames(const World& world, entt::entity e) {
    std::vector<std::string> out;
    if (!world.IsValid(e)) return out;
    const auto* mp = world.Registry().try_get<MeshPartComponent>(e);
    if (!mp) return out;
    auto asset = m_impl->GetOrLoad(mp->meshPath);
    if (!asset || !asset->skeleton) return out;

    auto names = asset->skeleton->joint_names();
    out.reserve(asset->skeleton->num_joints());
    for (int i = 0; i < asset->skeleton->num_joints(); ++i) {
        out.emplace_back(StripBoneIndexSuffix(names[i]));
    }
    return out;
}

bool AnimationManager::GetStaticMeshTriangles(
    const std::string& path,
    std::vector<glm::vec3>& outPositions,
    std::vector<glm::vec3>& outNormals,
    std::vector<glm::vec2>& outUvs,
    std::vector<uint32_t>& outIndices
) {
    auto asset = m_impl->GetOrLoad(path);
    if (!asset || asset->cpuPositions.empty() || asset->cpuIndices.empty()) return false;
    outPositions = asset->cpuPositions;
    outNormals   = asset->cpuNormals;
    outUvs       = asset->cpuUvs;
    outIndices   = asset->cpuIndices;
    return true;
}

void AnimationManager::Impl::SolveFootIK(
    World& world, entt::entity e, const SkinnedMeshAsset& asset,
    AnimatorRuntime& rt, FootIKRuntimeState& state, float dt, const PhysicsWorld& physics
) {
    const FootIKConfig& cfg = state.config;
    if (!cfg.enabled || cfg.legs.empty() || !asset.skeleton) return;

    const auto* tr = world.Registry().try_get<TransformComponent>(e);
    if (!tr) return;

    const float stepDt = std::clamp(dt, 0.0f, 0.1f);

    if (!state.initialized) {
        state.effWeight     = state.targetWeight;
        state.effLockWeight = state.targetLockWeight;
    } else {
        state.effWeight     = DampExp(state.effWeight, state.targetWeight, cfg.weightSmooth, stepDt);
        state.effLockWeight = DampExp(state.effLockWeight, state.targetLockWeight, cfg.weightSmooth, stepDt);
    }

    if (state.effWeight < 1e-4f) {
        for (auto& ls : state.legStates) {
            ls.isLocked  = false;
            ls.lockBlend = 0.0f;
            ls.initialized = false;
            ls.hasPrevFoot = false;
        }
        state.pelvisOffsetW = DampExp(state.pelvisOffsetW, 0.0f, cfg.pelvisSmooth, stepDt);
        return;
    }

    // Resolve skeleton joint indices once per bound mesh
    if (state.resolvedMeshPath != asset.path || state.legStates.size() != cfg.legs.size()) {
        state.resolvedMeshPath = asset.path;
        state.pelvisIdx = cfg.pelvisBone.empty() ? 0 : FindJointIndex(*asset.skeleton, cfg.pelvisBone);
        state.legStates.assign(cfg.legs.size(), FootIKLegState{});
        for (size_t i = 0; i < cfg.legs.size(); ++i) {
            state.legStates[i].hipIdx  = FindJointIndex(*asset.skeleton, cfg.legs[i].hipBone);
            state.legStates[i].kneeIdx = FindJointIndex(*asset.skeleton, cfg.legs[i].kneeBone);
            state.legStates[i].footIdx = FindJointIndex(*asset.skeleton, cfg.legs[i].footBone);
        }
    }

    const glm::mat4 entityWorld = world.GetWorldMatrix(e);
    const glm::vec3 curEntityPos = glm::vec3(entityWorld[3]);
    if (state.initialized && glm::distance(curEntityPos, state.prevEntityPos) > 1.5f) {
        state.ResetDynamic();
        state.effWeight     = state.targetWeight;
        state.effLockWeight = state.targetLockWeight;
    }
    state.prevEntityPos = curEntityPos;

    const glm::vec3 safeSize(
        std::abs(tr->size.x) > 1e-4f ? tr->size.x : 1.0f,
        std::abs(tr->size.y) > 1e-4f ? tr->size.y : 1.0f,
        std::abs(tr->size.z) > 1e-4f ? tr->size.z : 1.0f
    );
    const glm::mat4 modelToWorld = entityWorld * glm::scale(glm::mat4(1.0f), safeSize);
    const glm::mat4 worldToModel = glm::inverse(modelToWorld);
    const glm::mat3 modelToWorld3 = glm::mat3(modelToWorld);
    const glm::quat entityWorldRot = glm::normalize(glm::quat_cast(glm::mat3(entityWorld)));
    const glm::vec3 charUpW = glm::normalize(glm::vec3(entityWorld[1]));
    const float scaleY = std::abs(safeSize.y);
    const float horizScale = 0.5f * (std::abs(safeSize.x) + std::abs(safeSize.z));
    const float rootY = curEntityPos.y;

    const int numJoints = asset.skeleton->num_joints();
    if (static_cast<int>(rt.glmModels.size()) != numJoints) rt.glmModels.resize(numJoints);
    if (static_cast<int>(rt.subtreeMark.size()) != numJoints) rt.subtreeMark.resize(numJoints);
    auto& M = rt.glmModels;
    for (int j = 0; j < numJoints; ++j) {
        M[j] = OzzToGlm(rt.modelMatrices[j]);
    }
    const ozz::span<const int16_t> parents = asset.skeleton->joint_parents();

    SpatialFilter filter;
    filter.filterType = SpatialFilterType::Exclude;
    filter.respectCanCollide = true;
    filter.instances.reserve(1 + cfg.ignoreEntities.size());
    filter.instances.push_back(e);
    for (entt::entity ign : cfg.ignoreEntities) {
        if (ign != entt::null && world.IsValid(ign)) filter.instances.push_back(ign);
    }

    struct LegSolveData {
        bool      valid          = false;
        bool      hasGround      = false;
        float     ankleContactW  = 0.0f;
        float     heightContactW = 0.0f;
        float     rawDeltaY      = 0.0f;
        float     groundAnkleY   = 0.0f;
        glm::vec3 targetFootW{0.0f};
    };

    std::vector<LegSolveData> solve(cfg.legs.size());

    // Stages 1-3: Per-foot stance lock + 3-probe raycast ground sampling + damping
    for (size_t l = 0; l < cfg.legs.size(); ++l) {
        const FootIKLegConfig& legCfg = cfg.legs[l];
        FootIKLegState& ls = state.legStates[l];
        LegSolveData& sd = solve[l];

        if (ls.hipIdx < 0 || ls.kneeIdx < 0 || ls.footIdx < 0 ||
            ls.hipIdx >= numJoints || ls.kneeIdx >= numJoints || ls.footIdx >= numJoints) {
            continue;
        }
        sd.valid = true;

        const glm::vec3 animFootM = glm::vec3(M[ls.footIdx][3]);
        const glm::vec3 animFootW = glm::vec3(modelToWorld * glm::vec4(animFootM, 1.0f));
        const float soleWorld = legCfg.soleHeight * scaleY;
        const float animLiftM = std::max(0.0f, animFootM.y - legCfg.soleHeight);
        const float animLiftW = animLiftM * scaleY;

        sd.ankleContactW  = 1.0f - glm::smoothstep(0.015f, std::max(0.03f, cfg.groundContactWindow), animLiftM);
        sd.heightContactW = 1.0f - glm::smoothstep(0.03f, 0.55f, animLiftM) * 0.75f;

        // Foot horizontal forward in world XZ
        glm::vec3 footFwdW = modelToWorld3 * (glm::mat3(M[ls.footIdx]) * legCfg.footForwardAxis);
        footFwdW.y = 0.0f;
        if (glm::length(footFwdW) < 1e-4f) {
            footFwdW = glm::vec3(entityWorld[2]);
            footFwdW.y = 0.0f;
        }
        if (glm::length(footFwdW) < 1e-4f) footFwdW = glm::vec3(0.0f, 0.0f, 1.0f);
        footFwdW = glm::normalize(footFwdW);
        const glm::vec2 fwdXZ(footFwdW.x, footFwdW.z);
        const float curFootYaw = std::atan2(footFwdW.x, footFwdW.z);

        // Stage 2: World-space stance foot locking
        glm::vec2 queryXZ(animFootW.x, animFootW.z);
        if (cfg.footLockEnabled && state.effLockWeight > 0.05f) {
            float worldFootHorizSpeed = 0.0f;
            if (ls.hasPrevFoot && stepDt > 1e-4f) {
                worldFootHorizSpeed = glm::length(glm::vec2(animFootW.x - ls.prevAnimFootW.x,
                                                            animFootW.z - ls.prevAnimFootW.z)) / stepDt;
            }
            ls.prevAnimFootW = animFootW;
            ls.hasPrevFoot = true;

            if (!ls.isLocked && state.effLockWeight > 0.5f &&
                animLiftM <= cfg.footLockPlantHeight && worldFootHorizSpeed < 1.35f) {
                ls.isLocked   = true;
                ls.pinXZ      = queryXZ;
                ls.pinFootYaw = curFootYaw;
            } else if (ls.isLocked) {
                const float yawDiff = std::abs(std::atan2(std::sin(curFootYaw - ls.pinFootYaw),
                                                          std::cos(curFootYaw - ls.pinFootYaw)));
                if (state.effLockWeight <= 0.25f ||
                    animLiftM >= cfg.footLockReleaseHeight ||
                    glm::length(ls.pinXZ - queryXZ) >= cfg.footLockMaxRadius ||
                    yawDiff > glm::radians(32.0f)) {
                    ls.isLocked = false;
                }
            }

            ls.lockBlend = DampExp(ls.lockBlend, ls.isLocked ? 1.0f : 0.0f,
                                   ls.isLocked ? 32.0f : 18.0f, stepDt);
            if (!ls.isLocked) {
                ls.pinXZ.x = DampExp(ls.pinXZ.x, queryXZ.x, 14.0f, stepDt);
                ls.pinXZ.y = DampExp(ls.pinXZ.y, queryXZ.y, 14.0f, stepDt);
            }
            queryXZ = glm::mix(queryXZ, ls.pinXZ, ls.lockBlend * state.effLockWeight);
        } else {
            ls.isLocked      = false;
            ls.lockBlend     = DampExp(ls.lockBlend, 0.0f, 18.0f, stepDt);
            ls.pinXZ         = queryXZ;
            ls.prevAnimFootW = animFootW;
            ls.hasPrevFoot   = true;
        }

        // Stage 3: 3-probe multi-point ground sampling (heel, midsole, toe)
        const glm::vec2 probes[3] = {
            queryXZ - fwdXZ * (legCfg.heelOffset * horizScale),
            queryXZ + fwdXZ * (0.45f * legCfg.toeOffset * horizScale),
            queryXZ + fwdXZ * (legCfg.toeOffset * horizScale),
        };
        const float yStart = std::max(rootY, animFootW.y) + cfg.rayUp;
        const float rayLen = (yStart - rootY) + cfg.rayDown;
        const glm::vec3 rayDir(0.0f, -rayLen, 0.0f);

        RaycastHit hits[3];
        bool validHit[3] = {false, false, false};
        int validCount = 0;
        for (int p = 0; p < 3; ++p) {
            auto r = physics.Raycast(world, glm::vec3(probes[p].x, yStart, probes[p].y), rayDir, &filter);
            if (r && r->normal.y >= cfg.minWalkableNormalY &&
                r->position.y >= rootY - cfg.maxStepDown &&
                r->position.y <= rootY + cfg.maxStepUp) {
                hits[p] = *r;
                validHit[p] = true;
                ++validCount;
            }
        }

        glm::vec3 rawNormal(0.0f, 1.0f, 0.0f);
        float rawDeltaY = 0.0f;
        float groundAnkleY = animFootW.y - animLiftW;

        if (validCount > 0) {
            sd.hasGround = true;
            const int refIdx = validHit[1] ? 1 : (validHit[0] ? 0 : 2);
            const RaycastHit& refHit = hits[refIdx];

            bool continuous = true;
            glm::vec3 normalSum(0.0f);
            int bestIdx = refIdx;
            for (int p = 0; p < 3; ++p) {
                if (!validHit[p]) continue;
                normalSum += hits[p].normal;
                if (hits[p].position.y > hits[bestIdx].position.y) bestIdx = p;
                if (glm::dot(hits[p].normal, refHit.normal) <= 0.92f ||
                    std::abs(glm::dot(hits[p].position - refHit.position, refHit.normal)) >= 0.035f) {
                    continuous = false;
                }
            }

            if (continuous) {
                rawNormal = (glm::length(normalSum) > 1e-6f) ? glm::normalize(normalSum) : glm::vec3(0.0f, 1.0f, 0.0f);
                const float nySafe = std::max(rawNormal.y, 0.5f);
                const float yPlaneAtAnkle = refHit.position.y -
                    (rawNormal.x * (queryXZ.x - refHit.position.x) + rawNormal.z * (queryXZ.y - refHit.position.z)) / nySafe;
                groundAnkleY = yPlaneAtAnkle + soleWorld / std::max(rawNormal.y, 0.65f);
            } else {
                // Sharp discontinuity (stair edge / curb): support the foot on the highest valid hit
                rawNormal = hits[bestIdx].normal;
                groundAnkleY = hits[bestIdx].position.y + soleWorld / std::max(rawNormal.y, 0.65f);
            }

            rawDeltaY = (groundAnkleY + animLiftW) - animFootW.y;
            rawNormal = ClampNormalTilt(rawNormal, glm::radians(cfg.maxAnkleTiltDeg));
        }

        sd.rawDeltaY    = rawDeltaY;
        sd.groundAnkleY = groundAnkleY;

        if (!ls.initialized || !state.initialized) {
            ls.smoothedDeltaY = rawDeltaY;
            ls.smoothedNormal = rawNormal;
            ls.initialized    = true;
        } else {
            const float yRate = (rawDeltaY > ls.smoothedDeltaY) ? (cfg.footSmooth * 1.45f) : cfg.footSmooth;
            ls.smoothedDeltaY = DampExp(ls.smoothedDeltaY, rawDeltaY, yRate, stepDt);
            const glm::vec3 blendedN = glm::mix(rawNormal, ls.smoothedNormal, std::exp(-cfg.normalSmooth * stepDt));
            ls.smoothedNormal = (glm::length(blendedN) > 1e-6f) ? glm::normalize(blendedN) : glm::vec3(0.0f, 1.0f, 0.0f);
        }

        sd.targetFootW = glm::vec3(queryXZ.x, animFootW.y + ls.smoothedDeltaY, queryXZ.y);
        if (sd.hasGround) {
            sd.targetFootW.y = std::max(sd.targetFootW.y, groundAnkleY);
        }
    }

    // Stage 4: Dynamic pelvis drop so the lowest planted foot reaches without hyperextending
    bool anyGrounded = false;
    float minWeightedDelta = 0.0f;
    float minRawDelta = 0.0f;
    for (size_t l = 0; l < cfg.legs.size(); ++l) {
        const LegSolveData& sd = solve[l];
        if (!sd.valid || !sd.hasGround || sd.ankleContactW <= 0.2f) continue;
        const float wd = sd.rawDeltaY * sd.ankleContactW;
        if (!anyGrounded) {
            anyGrounded      = true;
            minWeightedDelta = wd;
            minRawDelta      = sd.rawDeltaY;
        } else {
            minWeightedDelta = std::min(minWeightedDelta, wd);
            minRawDelta      = std::min(minRawDelta, sd.rawDeltaY);
        }
    }

    float desiredPelvisW = 0.0f;
    if (anyGrounded) {
        if (minWeightedDelta < 0.0f) {
            desiredPelvisW = std::clamp(minWeightedDelta, -cfg.maxPelvisDrop, 0.0f);
        } else if (minRawDelta > 0.0f && cfg.maxPelvisLift > 0.0f) {
            desiredPelvisW = std::min(minRawDelta, cfg.maxPelvisLift);
        }
    }

    if (!state.initialized) {
        state.pelvisOffsetW = desiredPelvisW;
    } else {
        state.pelvisOffsetW = DampExp(state.pelvisOffsetW, desiredPelvisW, cfg.pelvisSmooth, stepDt);
    }

    const float pelvisShiftW = state.pelvisOffsetW * state.effWeight;
    if (state.pelvisIdx >= 0 && state.pelvisIdx < numJoints && std::abs(pelvisShiftW) > 1e-5f) {
        const glm::vec3 pelvisOffsetM = glm::vec3(worldToModel * glm::vec4(0.0f, pelvisShiftW, 0.0f, 0.0f));
        TranslateSubtree(M, rt.subtreeMark, parents, state.pelvisIdx, pelvisOffsetM);
    }

    // Stages 5 & 6: Rig-agnostic 2-bone analytical leg IK + ankle surface-normal alignment
    for (size_t l = 0; l < cfg.legs.size(); ++l) {
        const FootIKLegConfig& legCfg = cfg.legs[l];
        const FootIKLegState& ls = state.legStates[l];
        const LegSolveData& sd = solve[l];
        if (!sd.valid) continue;

        const glm::quat qAnimFootM = glm::normalize(glm::quat_cast(glm::mat3(M[ls.footIdx])));

        const glm::vec3 H = glm::vec3(M[ls.hipIdx][3]);
        const glm::vec3 K = glm::vec3(M[ls.kneeIdx][3]);
        const glm::vec3 A = glm::vec3(M[ls.footIdx][3]);
        const float L1 = glm::length(K - H);
        const float L2 = glm::length(A - K);
        if (L1 < 1e-4f || L2 < 1e-4f) continue;

        const glm::vec3 T_raw = glm::vec3(worldToModel * glm::vec4(sd.targetFootW, 1.0f));
        const glm::vec3 T = glm::mix(A, T_raw, state.effWeight * sd.heightContactW);

        // Softened reach clamping
        const glm::vec3 vecHT = T - H;
        const float dRaw = glm::length(vecHT);
        const float minD = std::abs(L1 - L2) + 0.02f;
        const float maxD = (L1 + L2) * 0.999f;
        const float softStart = (L1 + L2) * std::clamp(cfg.soften, 0.85f, 0.995f);
        float dClamped = dRaw;
        if (dRaw > softStart) {
            const float da = maxD - softStart;
            dClamped = (da > 1e-5f)
                ? (softStart + da * (1.0f - std::exp(-(dRaw - softStart) / da)))
                : std::min(dRaw, maxD);
        } else {
            dClamped = std::max(dRaw, minD);
        }
        const glm::vec3 dirHT = (dRaw > 1e-5f) ? (vecHT / dRaw) : glm::vec3(0.0f, -1.0f, 0.0f);
        const glm::vec3 T_final = H + dirHT * dClamped;

        // Rig-agnostic knee bend pole
        const glm::vec3 u1 = K - H;
        const glm::vec3 uHA = A - H;
        const glm::vec3 animPole = u1 - uHA * (glm::dot(u1, uHA) / std::max(glm::dot(uHA, uHA), 1e-6f));
        const glm::vec3 hint = (glm::length(legCfg.kneePoleHint) > 1e-4f)
            ? glm::normalize(legCfg.kneePoleHint) : glm::vec3(0.0f, 0.0f, 1.0f);
        const float animPoleLen = glm::length(animPole);
        const float bendAmt = glm::clamp((animPoleLen - 0.01f) / 0.04f, 0.0f, 1.0f);
        const glm::vec3 rawPole = (animPoleLen > 1e-5f)
            ? glm::normalize(glm::mix(hint, animPole / animPoleLen, bendAmt))
            : hint;
        glm::vec3 polePerp = rawPole - dirHT * glm::dot(rawPole, dirHT);
        if (glm::length(polePerp) < 1e-4f) {
            polePerp = hint - dirHT * glm::dot(hint, dirHT);
        }
        polePerp = (glm::length(polePerp) > 1e-5f) ? glm::normalize(polePerp) : glm::vec3(0.0f, 0.0f, 1.0f);

        // Law of cosines for knee position
        const float cosAlpha = glm::clamp(
            (L1 * L1 + dClamped * dClamped - L2 * L2) / (2.0f * L1 * dClamped), -1.0f, 1.0f);
        const float sinAlpha = std::sqrt(std::max(0.0f, 1.0f - cosAlpha * cosAlpha));
        const glm::vec3 K_new = H + dirHT * (L1 * cosAlpha) + polePerp * (L1 * sinAlpha);

        // Apply hip delta rotation around H
        const glm::vec3 oldThigh = glm::normalize(K - H);
        const glm::vec3 newThigh = glm::normalize(K_new - H);
        const glm::quat qHipSwing = QuatFromTo(oldThigh, newThigh);
        glm::quat qHipTwist(1.0f, 0.0f, 0.0f, 0.0f);
        const glm::vec3 oldShin = glm::normalize(A - K);
        const glm::vec3 newShin = glm::normalize(T_final - K_new);
        const glm::vec3 oldPlane = glm::cross(oldThigh, oldShin);
        const glm::vec3 newPlane = glm::cross(newThigh, newShin);
        if (glm::length(oldPlane) > 0.04f && glm::length(newPlane) > 0.04f) {
            const glm::vec3 rotOldPlane = glm::normalize(qHipSwing * glm::normalize(oldPlane));
            qHipTwist = glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                                   QuatFromTo(rotOldPlane, glm::normalize(newPlane)), bendAmt);
        }
        const glm::quat qHipDelta = glm::normalize(qHipTwist * qHipSwing);
        const glm::mat4 deltaHip = glm::translate(glm::mat4(1.0f), H) *
                                   glm::mat4_cast(qHipDelta) *
                                   glm::translate(glm::mat4(1.0f), -H);
        ApplyRigidDeltaToSubtree(M, rt.subtreeMark, parents, ls.hipIdx, deltaHip);

        // Apply knee delta rotation around K_new
        const glm::vec3 A1 = glm::vec3(M[ls.footIdx][3]);
        const glm::quat qKneeDelta = QuatFromTo(glm::normalize(A1 - K_new), glm::normalize(T_final - K_new));
        const glm::mat4 deltaKnee = glm::translate(glm::mat4(1.0f), K_new) *
                                    glm::mat4_cast(qKneeDelta) *
                                    glm::translate(glm::mat4(1.0f), -K_new);
        ApplyRigidDeltaToSubtree(M, rt.subtreeMark, parents, ls.kneeIdx, deltaKnee);

        // Stage 6: Ankle surface-normal alignment
        const float ankleAlignW = state.effWeight * sd.ankleContactW;
        if (ankleAlignW > 1e-4f) {
            const glm::quat qPostIkFootM = glm::normalize(glm::quat_cast(glm::mat3(M[ls.footIdx])));
            const glm::quat qSlopeTiltW  = QuatFromTo(charUpW, ls.smoothedNormal);
            const glm::quat qTargetFootM = glm::normalize(
                glm::inverse(entityWorldRot) * qSlopeTiltW * entityWorldRot * qAnimFootM);
            const glm::quat qFinalFootM  = glm::normalize(glm::slerp(qPostIkFootM, qTargetFootM, ankleAlignW));
            const glm::quat qDeltaFootM  = glm::normalize(qFinalFootM * glm::inverse(qPostIkFootM));
            const glm::vec3 footPivot    = glm::vec3(M[ls.footIdx][3]);
            const glm::mat4 deltaFoot    = glm::translate(glm::mat4(1.0f), footPivot) *
                                           glm::mat4_cast(qDeltaFootM) *
                                           glm::translate(glm::mat4(1.0f), -footPivot);
            ApplyRigidDeltaToSubtree(M, rt.subtreeMark, parents, ls.footIdx, deltaFoot);
        }
    }

    state.initialized = true;

    for (int j = 0; j < numJoints; ++j) {
        rt.modelMatrices[j] = GlmToOzz(M[j]);
    }
}

void AnimationManager::Update(World& world, float dt, const PhysicsWorld* physics) {
    auto view = world.Registry().view<MeshPartComponent, AnimatorComponent>();
    for (entt::entity e : view) {
        const auto& mp = view.get<MeshPartComponent>(e);
        auto& anim = view.get<AnimatorComponent>(e);

        auto asset = m_impl->GetOrLoad(mp.meshPath);
        if (!asset || !asset->isSkinned || !asset->skeleton) continue;

        auto& rt = m_impl->GetOrCreateRuntime(world, e);
        rt.EnsureBuffers(*asset);
        if (rt.asset != asset) rt.asset = asset;

        const OzzClip* curClip  = FindClip(*asset, anim.currentClip);
        const OzzClip* prevClip = (!anim.prevClip.empty()) ? FindClip(*asset, anim.prevClip) : nullptr;

        if (curClip && anim.playing) {
            AdvanceClipTime(anim.currentTime, dt, anim.speed, curClip->anim->duration(), anim.looped, anim.playing);
        }
        if (prevClip && anim.fadeDuration > 0.0f) {
            bool dummyPlaying = true;
            AdvanceClipTime(anim.prevTime, dt, anim.speed, prevClip->anim->duration(), anim.prevLooped, dummyPlaying);
            anim.fadeElapsed += dt;
            if (anim.fadeElapsed >= anim.fadeDuration) {
                anim.prevClip.clear();
                anim.fadeDuration = 0.0f;
                anim.fadeElapsed = 0.0f;
                anim.fadingToRest = false;
                prevClip = nullptr;
            }
        }

        ozz::span<const ozz::math::SoaTransform> finalLocals = asset->skeleton->joint_rest_poses();

        if (curClip && prevClip && anim.fadeDuration > 0.0f) {
            float alpha = std::clamp(anim.fadeElapsed / anim.fadeDuration, 0.0f, 1.0f);

            ozz::animation::SamplingJob sampleA;
            sampleA.animation = prevClip->anim.get();
            sampleA.context   = &rt.ctxA;
            sampleA.ratio     = std::clamp(anim.prevTime / prevClip->anim->duration(), 0.0f, 1.0f);
            sampleA.output    = ozz::make_span(rt.localsA);
            sampleA.Run();

            ozz::animation::SamplingJob sampleB;
            sampleB.animation = curClip->anim.get();
            sampleB.context   = &rt.ctxB;
            sampleB.ratio     = std::clamp(anim.currentTime / curClip->anim->duration(), 0.0f, 1.0f);
            sampleB.output    = ozz::make_span(rt.localsB);
            sampleB.Run();

            ozz::animation::BlendingJob::Layer layers[2];
            layers[0].transform = ozz::make_span(rt.localsA);
            layers[0].weight    = 1.0f - alpha;
            layers[1].transform = ozz::make_span(rt.localsB);
            layers[1].weight    = alpha;

            ozz::animation::BlendingJob blendJob;
            blendJob.threshold = 0.001f;
            blendJob.layers    = layers;
            blendJob.rest_pose = asset->skeleton->joint_rest_poses();
            blendJob.output    = ozz::make_span(rt.blendedLocals);
            if (blendJob.Run()) finalLocals = ozz::make_span(rt.blendedLocals);
        } else if (anim.fadingToRest && prevClip && anim.fadeDuration > 0.0f) {
            float alpha = std::clamp(anim.fadeElapsed / anim.fadeDuration, 0.0f, 1.0f);

            ozz::animation::SamplingJob sampleA;
            sampleA.animation = prevClip->anim.get();
            sampleA.context   = &rt.ctxA;
            sampleA.ratio     = std::clamp(anim.prevTime / prevClip->anim->duration(), 0.0f, 1.0f);
            sampleA.output    = ozz::make_span(rt.localsA);
            sampleA.Run();

            ozz::animation::BlendingJob::Layer layers[2];
            layers[0].transform = ozz::make_span(rt.localsA);
            layers[0].weight    = 1.0f - alpha;
            layers[1].transform = asset->skeleton->joint_rest_poses();
            layers[1].weight    = alpha;

            ozz::animation::BlendingJob blendJob;
            blendJob.threshold = 0.001f;
            blendJob.layers    = layers;
            blendJob.rest_pose = asset->skeleton->joint_rest_poses();
            blendJob.output    = ozz::make_span(rt.blendedLocals);
            if (blendJob.Run()) finalLocals = ozz::make_span(rt.blendedLocals);
        } else if (curClip) {
            ozz::animation::SamplingJob sampleJob;
            sampleJob.animation = curClip->anim.get();
            sampleJob.context   = &rt.ctxA;
            sampleJob.ratio     = std::clamp(anim.currentTime / curClip->anim->duration(), 0.0f, 1.0f);
            sampleJob.output    = ozz::make_span(rt.localsA);
            if (sampleJob.Run()) finalLocals = ozz::make_span(rt.localsA);
        }

        ozz::animation::LocalToModelJob ltmJob;
        ltmJob.skeleton = asset->skeleton.get();
        ltmJob.input    = finalLocals;
        ltmJob.output   = ozz::make_span(rt.modelMatrices);
        if (!ltmJob.Run()) continue;

        if (physics) {
            auto ikIt = m_impl->footIK.find(WorldEntityKey{&world, e});
            if (ikIt != m_impl->footIK.end()) {
                m_impl->SolveFootIK(world, e, *asset, rt, ikIt->second, dt, *physics);
            }
        }

        const int count = std::min(static_cast<int>(asset->skinToOzzJoint.size()), kMaxBones);
        rt.boneCount = count;
        for (int i = 0; i < count; ++i) {
            int ozzIdx = asset->skinToOzzJoint[i];
            rt.boneMatrices[i] = OzzToGlm(rt.modelMatrices[ozzIdx]) * asset->inverseBindMatrices[i];
        }
    }
}

bool AnimationManager::FillMeshDraw(const World& world, entt::entity e, CustomMeshDraw& out) {
    const auto* mp = world.Registry().try_get<MeshPartComponent>(e);
    if (!mp) return false;

    auto asset = m_impl->GetOrLoad(mp->meshPath);
    if (!asset || asset->vao == 0) return false;

    out.vao       = asset->vao;
    out.count     = asset->indexCount;
    out.indexed   = true;
    out.indexType = GL_UNSIGNED_INT;
    out.albedoTex = asset->albedoTex;
    out.isSkinned = asset->isSkinned;
    out.boundsCenter = asset->aabbCenter;
    out.boundsHalf   = asset->aabbHalfExtents;

    if (asset->isSkinned) {
        auto it = m_impl->runtimes.find(WorldEntityKey{&world, e});
        if (it != m_impl->runtimes.end() && it->second->boneCount > 0) {
            out.boneMatrices = it->second->boneMatrices.data();
            out.boneCount    = it->second->boneCount;
        } else {
            out.isSkinned = false;
        }
    }
    return true;
}

bool AnimationManager::FillMeshCollider(const World& world, entt::entity e, MeshColliderData& out) {
    const auto* mp = world.Registry().try_get<MeshPartComponent>(e);
    if (!mp) return false;

    auto asset = m_impl->GetOrLoad(mp->meshPath);
    if (!asset) return false;

    out.localVertices        = asset->colliderVertices;
    out.localAabbCenter      = asset->aabbCenter;
    out.localAabbHalfExtents = asset->aabbHalfExtents;
    return true;
}

bool AnimationManager::GetMeshBounds(const World& world, entt::entity e, glm::vec3& center, glm::vec3& halfExtents) {
    const auto* mp = world.Registry().try_get<MeshPartComponent>(e);
    const auto asset = mp ? m_impl->GetOrLoad(mp->meshPath) : nullptr;
    if (!asset) return false;
    center = asset->aabbCenter;
    halfExtents = asset->aabbHalfExtents;
    return true;
}

} // namespace velvet
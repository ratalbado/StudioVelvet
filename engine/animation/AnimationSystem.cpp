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
        if (albedoTex) { glDeleteTextures(1, &albedoTex); albedoTex = 0; }
        if (ebo)       { glDeleteBuffers(1, &ebo); ebo = 0; }
        if (vbo)       { glDeleteBuffers(1, &vbo); vbo = 0; }
        if (vao)       { glDeleteVertexArrays(1, &vao); vao = 0; }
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
    if (!pixels || w <= 0 || h <= 0) return 0;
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
}

void AnimationManager::ResetWorldPlayback(World& world) {
    ClearWorldRuntime(&world);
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

void AnimationManager::Update(World& world, float dt) {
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
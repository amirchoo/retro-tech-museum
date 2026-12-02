#include "scene/gpu_scene.h"

#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>

#include <stb_image.h>

#include "core/shader.h"  // assetPath

namespace rtm {

namespace {

float asF(uint32_t i) {
    assert(i < gpu::kMaxIndex && "index too large to store exactly in a float texel");
    return static_cast<float>(i);
}

void appendNodes(std::vector<glm::vec4>& texels, const std::vector<BvhNode>& nodes) {
    for (const BvhNode& n : nodes) {
        texels.emplace_back(n.bounds.min, asF(n.leftOrFirst));
        texels.emplace_back(n.bounds.max, asF(n.count));
    }
}

float srgbToLinear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

// The tracer cannot sample textures yet (see GPU_LAYOUT.md section 3). Until it can, a material
// with a base colour map is traced with baseColor * the map's average linear colour, so the
// flat tracer colour roughly matches raster. Missing/unreadable file -> 1 (baseColor unchanged).
// TODO: remove once the tracer samples baseColorTex.
glm::vec3 averageTextureColor(const std::string& relativePath) {
    static std::unordered_map<std::string, glm::vec3> cache;
    const auto found = cache.find(relativePath);
    if (found != cache.end()) return found->second;

    glm::vec3 avg(1.0f);
    int w = 0, h = 0, ch = 0;
    unsigned char* px = stbi_load(assetPath(relativePath).c_str(), &w, &h, &ch, 3);
    if (px != nullptr && w > 0 && h > 0) {
        glm::dvec3 sum(0.0);
        const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
        for (size_t i = 0; i < n; ++i)
            for (int k = 0; k < 3; ++k) sum[k] += srgbToLinear(px[i * 3 + k] / 255.0f);
        avg = glm::vec3(sum / static_cast<double>(n));
    }
    if (px != nullptr) stbi_image_free(px);
    cache.emplace(relativePath, avg);
    return avg;
}

glm::vec3 tracerBaseColor(const Scene& scene, const Material& m) {
    if (m.baseColorTex < 0 || static_cast<size_t>(m.baseColorTex) >= scene.texturePaths.size()) return m.baseColor;
    return m.baseColor * averageTextureColor(scene.texturePaths[static_cast<size_t>(m.baseColorTex)]);
}

glm::vec3 triVertex(const std::vector<glm::vec4>& tris, const std::vector<glm::vec4>& pos, uint32_t t, int k) {
    return glm::vec3(pos[static_cast<size_t>(tris[t][k])]);
}

}  // namespace

// Binned SAH builder (Wald 2007 style).
//  - Splits on triangle centroids into kSahBins bins per axis and picks the cheapest plane by
//    the surface area heuristic: cost = Ctrav + (A_L * N_L + A_R * N_R) / A_parent.
//  - Stops at small leaves or when splitting costs more than a leaf (unless the leaf would be
//    huge). Depth is capped below RTM_STACK_SIZE (32) in scene_access.glsl: traversal pushes at
//    most one node per level, and a deeper tree would silently drop nodes on the GPU.
//  - Children are always allocated as a consecutive pair, as the node format requires.
uint32_t buildBlas(std::vector<BvhNode>& out, std::vector<glm::vec4>& triangles,
                   const std::vector<glm::vec4>& vertPos, uint32_t triFirst, uint32_t triCount) {
    constexpr int kSahBins = 16;
    constexpr uint32_t kMinLeaf = 2;    // never split below this
    constexpr uint32_t kMaxLeaf = 8;    // force a split above this even if SAH prefers a leaf
    constexpr int kMaxDepth = 28;       // < RTM_STACK_SIZE (32), with margin
    constexpr float kTraversalCost = 1.0f;  // relative to one triangle test

    // Per-triangle bounds and centroids, indexed by local triangle id (0..triCount).
    std::vector<AABB> triBounds(triCount);
    std::vector<glm::vec3> centroids(triCount);
    std::vector<uint32_t> order(triCount);
    for (uint32_t i = 0; i < triCount; ++i) {
        for (int k = 0; k < 3; ++k) triBounds[i].grow(triVertex(triangles, vertPos, triFirst + i, k));
        centroids[i] = triBounds[i].center();
        order[i] = i;
    }

    const uint32_t rootIndex = static_cast<uint32_t>(out.size());
    out.emplace_back();

    struct Task { uint32_t node, begin, end; int depth; };  // [begin, end) into `order`
    std::vector<Task> tasks{{rootIndex, 0, triCount, 0}};

    while (!tasks.empty()) {
        const Task task = tasks.back();
        tasks.pop_back();
        const uint32_t count = task.end - task.begin;

        AABB bounds, centroidBounds;
        for (uint32_t i = task.begin; i < task.end; ++i) {
            bounds.grow(triBounds[order[i]]);
            centroidBounds.grow(centroids[order[i]]);
        }
        auto makeLeaf = [&] {
            out[task.node].bounds = bounds;
            out[task.node].leftOrFirst = triFirst + task.begin;
            out[task.node].count = count;
        };
        if (count == 0) {
            // Empty mesh (only the root can be empty). count == 0 would read as an interior node,
            // so make a box no ray can reach: traversal rejects it at the root AABB test and never
            // looks at its contents.
            out[task.node].bounds = AABB{glm::vec3(1e30f), glm::vec3(1e30f)};
            out[task.node].leftOrFirst = triFirst;
            out[task.node].count = 1;
            continue;
        }
        if (count <= kMinLeaf || task.depth >= kMaxDepth) { makeLeaf(); continue; }

        // Find the cheapest binned split over all three axes.
        const glm::vec3 cExtent = centroidBounds.extent();
        float bestCost = FLT_MAX;
        int bestAxis = -1, bestSplit = -1;  // bins [0, bestSplit) go left
        for (int axis = 0; axis < 3; ++axis) {
            if (cExtent[axis] <= 1e-9f) continue;
            struct Bin { AABB bounds; uint32_t count = 0; } bins[kSahBins];
            const float scale = static_cast<float>(kSahBins) / cExtent[axis];
            for (uint32_t i = task.begin; i < task.end; ++i) {
                const uint32_t t = order[i];
                const int b = std::min(kSahBins - 1, static_cast<int>((centroids[t][axis] - centroidBounds.min[axis]) * scale));
                bins[b].bounds.grow(triBounds[t]);
                ++bins[b].count;
            }
            // Sweep: right-to-left prefix areas, then left-to-right evaluation.
            float rightArea[kSahBins];
            uint32_t rightCount[kSahBins];
            AABB acc;
            uint32_t n = 0;
            for (int b = kSahBins - 1; b > 0; --b) {
                acc.grow(bins[b].bounds);
                n += bins[b].count;
                rightArea[b] = acc.surfaceArea();
                rightCount[b] = n;
            }
            acc = AABB{};
            n = 0;
            for (int split = 1; split < kSahBins; ++split) {
                acc.grow(bins[split - 1].bounds);
                n += bins[split - 1].count;
                if (n == 0 || rightCount[split] == 0) continue;
                const float cost = acc.surfaceArea() * static_cast<float>(n) +
                                   rightArea[split] * static_cast<float>(rightCount[split]);
                if (cost < bestCost) { bestCost = cost; bestAxis = axis; bestSplit = split; }
            }
        }

        const float parentArea = std::max(bounds.surfaceArea(), 1e-12f);
        const float splitCost = kTraversalCost + bestCost / parentArea;
        const float leafCost = static_cast<float>(count);
        // All centroids coincide (bestAxis < 0) or a leaf is cheaper and still small: stop.
        if (bestAxis < 0 || (splitCost >= leafCost && count <= kMaxLeaf)) { makeLeaf(); continue; }

        // Partition by bin; both sides are non-empty because the split came from the sweep.
        const float scale = static_cast<float>(kSahBins) / cExtent[bestAxis];
        const float axisMin = centroidBounds.min[bestAxis];
        const auto mid = std::partition(order.begin() + task.begin, order.begin() + task.end, [&](uint32_t t) {
            const int b = std::min(kSahBins - 1, static_cast<int>((centroids[t][bestAxis] - axisMin) * scale));
            return b < bestSplit;
        });
        const uint32_t midIndex = static_cast<uint32_t>(mid - order.begin());

        const uint32_t left = static_cast<uint32_t>(out.size());
        out.emplace_back();
        out.emplace_back();
        out[task.node].bounds = bounds;
        out[task.node].leftOrFirst = left;
        out[task.node].count = 0;
        tasks.push_back({left + 1, midIndex, task.end, task.depth + 1});
        tasks.push_back({left, task.begin, midIndex, task.depth + 1});
    }

    // Apply the new triangle order to this mesh's range (leaves index it directly).
    std::vector<glm::vec4> reordered(triCount);
    for (uint32_t i = 0; i < triCount; ++i) reordered[i] = triangles[triFirst + order[i]];
    std::copy(reordered.begin(), reordered.end(), triangles.begin() + triFirst);
    return rootIndex;
}

GpuSceneData packScene(const Scene& scene) {
    GpuSceneData d;
    std::vector<BvhNode> blas;

    for (const Mesh& mesh : scene.meshes) {
        GpuMeshRange r;
        r.vertexOffset = static_cast<uint32_t>(d.vertPos.size());
        r.triFirst = static_cast<uint32_t>(d.triangles.size());

        for (const Vertex& v : mesh.vertices) {
            d.vertPos.emplace_back(v.position, v.uv.x);
            d.vertAttr.emplace_back(v.normal, v.uv.y);
        }
        for (const SubMesh& sm : mesh.submeshes) {
            for (uint32_t i = sm.firstIndex; i + 2 < sm.firstIndex + sm.indexCount; i += 3) {
                d.triangles.emplace_back(asF(r.vertexOffset + mesh.indices[i]),
                                         asF(r.vertexOffset + mesh.indices[i + 1]),
                                         asF(r.vertexOffset + mesh.indices[i + 2]),
                                         asF(static_cast<uint32_t>(sm.material)));
            }
        }
        r.triCount = static_cast<uint32_t>(d.triangles.size()) - r.triFirst;
        r.blasRoot = buildBlas(blas, d.triangles, d.vertPos, r.triFirst, r.triCount);
        d.meshRanges.push_back(r);
    }
    appendNodes(d.blasNodes, blas);

    for (const Material& m : scene.materials) {
        d.materials.emplace_back(tracerBaseColor(scene, m), m.metallic);
        d.materials.emplace_back(m.emission, m.roughness);
        d.materials.emplace_back(m.ior, m.transmission, static_cast<float>(m.baseColorTex),
                                 static_cast<float>(m.normalTex));
    }

    packInstances(scene, d);
    return d;
}

void packInstances(const Scene& scene, GpuSceneData& d) {
    d.instances.clear();
    d.tlasNodes.clear();

    // TLAS over instance world AABBs. Few instances (~10), so a single leaf is
    // genuinely fine for now; swap for a small SAH/median build if we ever get many.
    BvhNode root;
    for (uint32_t i = 0; i < scene.instances.size(); ++i) {
        const Instance& inst = scene.instances[i];
        const GpuMeshRange& r = d.meshRanges[static_cast<size_t>(inst.mesh)];
        const glm::mat4 o2w = inst.transform.matrix();
        const glm::mat4 w2o = glm::inverse(o2w);
        root.bounds.grow(scene.meshes[static_cast<size_t>(inst.mesh)].bounds.transformed(o2w));

        // Rows of world->object (GLM is column-major: row k = (m[0][k], m[1][k], m[2][k], m[3][k])).
        for (int k = 0; k < 3; ++k) d.instances.emplace_back(w2o[0][k], w2o[1][k], w2o[2][k], w2o[3][k]);
        d.instances.emplace_back(asF(r.blasRoot), asF(r.triFirst), asF(r.triCount), asF(i));
    }
    root.leftOrFirst = 0;
    root.count = static_cast<uint32_t>(scene.instances.size());
    appendNodes(d.tlasNodes, {root});
}

// ---------------------------------------------------------------------------

GpuScene::~GpuScene() { glDeleteTextures(kCount, tex_); }

void GpuScene::uploadTexture(int slot, const std::vector<glm::vec4>& texels) {
    if (!tex_[slot]) glGenTextures(1, &tex_[slot]);
    const int w = gpu::kTexWidth;
    const int h = std::max(1, static_cast<int>((texels.size() + w - 1) / w));
    std::vector<glm::vec4> padded(static_cast<size_t>(w) * h, glm::vec4(0.0f));
    std::copy(texels.begin(), texels.end(), padded.begin());

    glBindTexture(GL_TEXTURE_2D, tex_[slot]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, w, h, 0, GL_RGBA, GL_FLOAT, padded.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    GL_CHECK("GpuScene::uploadTexture");
}

void GpuScene::upload(const Scene& scene) {
    data_ = packScene(scene);
    uploadTexture(kVertPos, data_.vertPos);
    uploadTexture(kVertAttr, data_.vertAttr);
    uploadTexture(kTriangles, data_.triangles);
    uploadTexture(kBlas, data_.blasNodes);
    uploadTexture(kTlas, data_.tlasNodes);
    uploadTexture(kInstances, data_.instances);
    uploadTexture(kMaterials, data_.materials);

    const size_t bytes = 16 * (data_.vertPos.size() + data_.vertAttr.size() + data_.triangles.size() +
                               data_.blasNodes.size() + data_.tlasNodes.size() + data_.instances.size() +
                               data_.materials.size());
    std::printf("[GpuScene] %zu verts, %zu tris, %zu BLAS nodes, %zu instances, %.2f MB\n",
                data_.vertPos.size(), data_.triangles.size(), data_.blasNodes.size() / 2,
                data_.instances.size() / gpu::kTexelsPerInstance, static_cast<double>(bytes) / (1024.0 * 1024.0));
}

void GpuScene::updateInstances(const Scene& scene) {
    packInstances(scene, data_);
    uploadTexture(kTlas, data_.tlasNodes);
    uploadTexture(kInstances, data_.instances);
}

void GpuScene::bind(GLuint program) const {
    static const struct { const char* name; int slot; int unit; } kBindings[] = {
        {"uVertPos", kVertPos, gpu::kUnitVertPos},       {"uVertAttr", kVertAttr, gpu::kUnitVertAttr},
        {"uTriangles", kTriangles, gpu::kUnitTriangles}, {"uBlasNodes", kBlas, gpu::kUnitBlasNodes},
        {"uTlasNodes", kTlas, gpu::kUnitTlasNodes},      {"uInstances", kInstances, gpu::kUnitInstances},
        {"uMaterials", kMaterials, gpu::kUnitMaterials},
    };
    for (const auto& b : kBindings) {
        glActiveTexture(GL_TEXTURE0 + b.unit);
        glBindTexture(GL_TEXTURE_2D, tex_[b.slot]);
        glUniform1i(glGetUniformLocation(program, b.name), b.unit);
    }
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(glGetUniformLocation(program, "uTlasRoot"), 0);
    GL_CHECK("GpuScene::bind");
}

}  // namespace rtm

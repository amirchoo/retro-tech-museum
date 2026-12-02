// Tests for the GPU scene layout + two-level BVH, entirely on the CPU.
// traceGpuData() is a line-by-line C++ replica of shaders/scene_access.glsl, reading the
// exact arrays that get uploaded. If it agrees with brute force, the GLSL will too
// (modulo float precision) -- and any future BVH builder is validated by the same test.
#include <algorithm>
#include <cmath>
#include <random>
#include <set>

#include <glm/gtc/quaternion.hpp>

#include "scene/gpu_scene.h"
#include "scene/gallery.h"
#include "test.h"

using namespace rtm;

namespace {

constexpr float kInf = 1e30f;

struct Hit { float t = kInf; int tri = -1; int instance = -1; };

float intersectAABB(glm::vec3 o, glm::vec3 invD, glm::vec3 bmin, glm::vec3 bmax, float tMax) {
    const glm::vec3 t0 = (bmin - o) * invD, t1 = (bmax - o) * invD;
    const glm::vec3 tmin = glm::min(t0, t1), tmax = glm::max(t0, t1);
    const float tn = std::max(std::max(tmin.x, tmin.y), std::max(tmin.z, 0.0f));
    const float tf = std::min(std::min(tmax.x, tmax.y), std::min(tmax.z, tMax));
    return tn <= tf ? tn : kInf;
}

bool intersectTri(glm::vec3 o, glm::vec3 d, glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, float tMax, float& t) {
    const glm::vec3 e1 = p1 - p0, e2 = p2 - p0, pv = glm::cross(d, e2);
    const float det = glm::dot(e1, pv);
    if (std::abs(det) < 1e-12f) return false;
    const float inv = 1.0f / det;
    const glm::vec3 tv = o - p0;
    const float u = glm::dot(tv, pv) * inv;
    if (u < 0.0f || u > 1.0f) return false;
    const glm::vec3 qv = glm::cross(tv, e1);
    const float v = glm::dot(d, qv) * inv;
    if (v < 0.0f || u + v > 1.0f) return false;
    t = glm::dot(e2, qv) * inv;
    return t > 1e-6f && t < tMax;
}

glm::vec3 safeInv(glm::vec3 d) {
    const float e = 1e-12f;
    return 1.0f / glm::vec3(std::abs(d.x) > e ? d.x : e, std::abs(d.y) > e ? d.y : e, std::abs(d.z) > e ? d.z : e);
}

int I(float f) { return static_cast<int>(f); }

// Generic stack traversal over a node array; leafFn(first, count) handles leaves.
template <class LeafFn>
void traverse(const std::vector<glm::vec4>& nodes, int root, glm::vec3 o, glm::vec3 d, const Hit& hit, LeafFn leafFn) {
    const glm::vec3 invD = safeInv(d);
    if (intersectAABB(o, invD, nodes[root * 2], nodes[root * 2 + 1], hit.t) == kInf) return;
    int stack[32], sp = 0, node = root;
    while (true) {
        const glm::vec4 a = nodes[node * 2], b = nodes[node * 2 + 1];
        const int first = I(a.w), count = I(b.w);
        if (count > 0) {
            leafFn(first, count);
        } else {
            int l = first, r = first + 1;
            float tl = intersectAABB(o, invD, nodes[l * 2], nodes[l * 2 + 1], hit.t);
            float tr = intersectAABB(o, invD, nodes[r * 2], nodes[r * 2 + 1], hit.t);
            if (tl > tr) { std::swap(tl, tr); std::swap(l, r); }
            if (tl < kInf) {
                if (tr < kInf && sp < 32) stack[sp++] = r;
                node = l;
                continue;
            }
        }
        if (sp == 0) break;
        node = stack[--sp];
    }
}

Hit traceGpuData(const GpuSceneData& g, glm::vec3 o, glm::vec3 d) {
    Hit hit;
    traverse(g.tlasNodes, 0, o, d, hit, [&](int first, int count) {
        for (int i = first; i < first + count; ++i) {
            const glm::vec4 r0 = g.instances[i * 4], r1 = g.instances[i * 4 + 1], r2 = g.instances[i * 4 + 2];
            const glm::vec4 info = g.instances[i * 4 + 3];
            const glm::vec3 oo(glm::dot(glm::vec3(r0), o) + r0.w, glm::dot(glm::vec3(r1), o) + r1.w, glm::dot(glm::vec3(r2), o) + r2.w);
            const glm::vec3 od(glm::dot(glm::vec3(r0), d), glm::dot(glm::vec3(r1), d), glm::dot(glm::vec3(r2), d));
            traverse(g.blasNodes, I(info.x), oo, od, hit, [&](int tf, int tc) {
                for (int t = tf; t < tf + tc; ++t) {
                    const glm::vec4 tri = g.triangles[t];
                    float tt;
                    if (intersectTri(oo, od, g.vertPos[I(tri.x)], g.vertPos[I(tri.y)], g.vertPos[I(tri.z)], hit.t, tt)) {
                        hit.t = tt; hit.tri = t; hit.instance = i;
                    }
                }
            });
        }
    });
    return hit;
}

struct WorldTriangles {
    AABB bounds;
    std::vector<glm::vec3> vertices;
};

std::vector<WorldTriangles> worldTriangles(const Scene& scene) {
    std::vector<WorldTriangles> instances;
    for (const auto& instance : scene.instances) {
        const auto matrix = instance.transform.matrix();
        const auto& mesh = scene.meshes[instance.mesh];
        auto& world = instances.emplace_back();
        world.vertices.reserve(mesh.indices.size());
        for (auto index : mesh.indices) {
            const glm::vec3 position = matrix * glm::vec4(mesh.vertices[index].position, 1.0f);
            world.bounds.grow(position);
            world.vertices.push_back(position);
        }
    }
    return instances;
}

// Scan world-space triangles using only independently derived instance bounds.
Hit traceBruteForce(const std::vector<WorldTriangles>& instances, glm::vec3 o, glm::vec3 d) {
    Hit hit;
    const glm::vec3 invD = safeInv(d);
    for (size_t i = 0; i < instances.size(); ++i) {
        const auto& world = instances[i];
        if (intersectAABB(o, invD, world.bounds.min, world.bounds.max, hit.t) == kInf) continue;
        for (size_t k = 0; k + 2 < world.vertices.size(); k += 3) {
            float t;
            if (intersectTri(o, d, world.vertices[k], world.vertices[k + 1], world.vertices[k + 2], hit.t, t)) {
                hit.t = t;
                hit.instance = static_cast<int>(i);
            }
        }
    }
    return hit;
}

Scene rotatedTestScene() {
    Scene s = makeGallery();
    // Non-trivial transforms: arbitrary axis rotation + non-uniform scale on an exhibit.
    s.instances[2].transform.rotation = glm::angleAxis(0.7f, glm::normalize(glm::vec3(1, 2, 0.5f)));
    s.instances[2].transform.scale = {1.5f, 0.8f, 1.2f};
    return s;
}

// Checks a BVH node array: bounds contain children / items, every item referenced exactly once.
template <class ItemBounds>
bool validateBvh(const std::vector<glm::vec4>& nodes, int root, uint32_t itemFirst, uint32_t itemCount, ItemBounds itemBounds) {
    std::multiset<uint32_t> seen;
    bool ok = true;
    std::vector<int> stack{root};
    auto contains = [](const AABB& outer, const AABB& inner) {
        const float e = 1e-4f;
        return glm::all(glm::lessThanEqual(outer.min - e, inner.min)) && glm::all(glm::greaterThanEqual(outer.max + e, inner.max));
    };
    while (!stack.empty()) {
        const int n = stack.back();
        stack.pop_back();
        const AABB nb{glm::vec3(nodes[n * 2]), glm::vec3(nodes[n * 2 + 1])};
        const uint32_t first = static_cast<uint32_t>(nodes[n * 2].w), count = static_cast<uint32_t>(nodes[n * 2 + 1].w);
        if (count > 0) {
            for (uint32_t i = first; i < first + count; ++i) {
                seen.insert(i);
                ok &= contains(nb, itemBounds(i));
            }
        } else {
            for (int c = 0; c < 2; ++c) {
                const int child = static_cast<int>(first) + c;
                ok &= contains(nb, AABB{glm::vec3(nodes[child * 2]), glm::vec3(nodes[child * 2 + 1])});
                stack.push_back(child);
            }
        }
    }
    ok &= seen.size() == itemCount;
    for (uint32_t i = itemFirst; i < itemFirst + itemCount; ++i) ok &= seen.count(i) == 1;
    return ok;
}

}  // namespace

TEST(pack_ranges_and_indices) {
    const Scene s = makeGallery();
    const GpuSceneData g = packScene(s);

    size_t verts = 0, tris = 0;
    for (const Mesh& m : s.meshes) { verts += m.vertices.size(); tris += m.triangleCount(); }
    CHECK(g.vertPos.size() == verts);
    CHECK(g.vertAttr.size() == verts);
    CHECK(g.triangles.size() == tris);
    CHECK(g.meshRanges.size() == s.meshes.size());
    CHECK(g.instances.size() == s.instances.size() * gpu::kTexelsPerInstance);
    CHECK(g.materials.size() == s.materials.size() * gpu::kTexelsPerMaterial);

    for (size_t mi = 0; mi < s.meshes.size(); ++mi) {
        const GpuMeshRange& r = g.meshRanges[mi];
        const uint32_t vEnd = r.vertexOffset + static_cast<uint32_t>(s.meshes[mi].vertices.size());
        for (uint32_t t = r.triFirst; t < r.triFirst + r.triCount; ++t) {
            for (int k = 0; k < 3; ++k) {
                const uint32_t v = static_cast<uint32_t>(g.triangles[t][k]);
                CHECK(v >= r.vertexOffset && v < vEnd);  // triangles never point into another mesh
            }
            const int mat = static_cast<int>(g.triangles[t].w);
            CHECK(mat >= 0 && mat < static_cast<int>(s.materials.size()));
        }
    }
}

TEST(instance_rows_are_world_to_object) {
    const Scene s = rotatedTestScene();
    const GpuSceneData g = packScene(s);
    for (size_t i = 0; i < s.instances.size(); ++i) {
        const glm::mat4 o2w = s.instances[i].transform.matrix();
        const glm::vec3 pObj(0.3f, -0.2f, 0.9f);
        const glm::vec3 pWorld = o2w * glm::vec4(pObj, 1.0f);
        const glm::vec4 r0 = g.instances[i * 4], r1 = g.instances[i * 4 + 1], r2 = g.instances[i * 4 + 2];
        const glm::vec3 back(glm::dot(glm::vec3(r0), pWorld) + r0.w, glm::dot(glm::vec3(r1), pWorld) + r1.w,
                             glm::dot(glm::vec3(r2), pWorld) + r2.w);
        CHECK(glm::length(back - pObj) < 1e-4f);
    }
}

TEST(bvh_invariants) {
    const Scene s = rotatedTestScene();
    const GpuSceneData g = packScene(s);
    for (const GpuMeshRange& r : g.meshRanges) {
        CHECK(validateBvh(g.blasNodes, static_cast<int>(r.blasRoot), r.triFirst, r.triCount, [&](uint32_t t) {
            AABB b;
            for (int k = 0; k < 3; ++k) b.grow(glm::vec3(g.vertPos[static_cast<size_t>(g.triangles[t][k])]));
            return b;
        }));
    }
    CHECK(validateBvh(g.tlasNodes, 0, 0, static_cast<uint32_t>(s.instances.size()), [&](uint32_t i) {
        const Instance& inst = s.instances[i];
        return s.meshes[static_cast<size_t>(inst.mesh)].bounds.transformed(inst.transform.matrix());
    }));
}

TEST(traversal_matches_brute_force) {
    const Scene s = rotatedTestScene();
    const GpuSceneData g = packScene(s);
    const auto reference = worldTriangles(s);
    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> U(-1.0f, 1.0f);

    int mismatches = 0, hits = 0;
    const int kRays = 20000;
    for (int i = 0; i < kRays; ++i) {
        const glm::vec3 o(U(rng) * 2.0f, 1.0f + U(rng) * 0.9f, U(rng) * 6.5f);  // inside the hallway
        const glm::vec3 d = glm::normalize(glm::vec3(U(rng), U(rng), U(rng)) + glm::vec3(0, 0, -0.3f));
        const Hit a = traceGpuData(g, o, d), b = traceBruteForce(reference, o, d);
        const bool bothMiss = a.t >= kInf && b.t >= kInf;
        const bool sameHit = std::abs(a.t - b.t) < 1e-3f * std::max(1.0f, b.t);
        if (!bothMiss && !sameHit) ++mismatches;
        if (b.t < kInf) ++hits;
    }
    std::printf("  %d rays, %d hits, %d mismatches\n", kRays, hits, mismatches);
    CHECK(hits > kRays * 9 / 10);  // closed room: nearly every ray must hit something
    CHECK(mismatches == 0);
}

// Max depth of a BVH node array (root = depth 0).
int bvhDepth(const std::vector<BvhNode>& nodes, uint32_t root) {
    int maxDepth = 0;
    std::vector<std::pair<uint32_t, int>> stack{{root, 0}};
    while (!stack.empty()) {
        const auto [n, depth] = stack.back();
        stack.pop_back();
        maxDepth = std::max(maxDepth, depth);
        if (nodes[n].count == 0) {
            stack.push_back({nodes[n].leftOrFirst, depth + 1});
            stack.push_back({nodes[n].leftOrFirst + 1, depth + 1});
        }
    }
    return maxDepth;
}

// Builds a BLAS over `tris` (with a dummy mesh in front, so indices are absolute) and checks
// invariants, depth, and that traversal finds exactly the brute-force closest hit.
void checkBlasOnSoup(std::vector<glm::vec4> verts, int triCount, std::mt19937& rng) {
    std::vector<glm::vec4> triangles;
    triangles.emplace_back(0, 1, 2, 0);  // another mesh's triangle: must stay untouched
    for (int t = 0; t < triCount; ++t)
        triangles.emplace_back(3 + 3 * t, 4 + 3 * t, 5 + 3 * t, 0);
    const std::vector<glm::vec4> before = triangles;

    std::vector<BvhNode> nodes;
    nodes.emplace_back();  // pretend another mesh's root came first: indices must be absolute
    const uint32_t root = buildBlas(nodes, triangles, verts, 1, static_cast<uint32_t>(triCount));
    CHECK(root == 1);
    CHECK(triangles[0] == before[0]);
    CHECK(bvhDepth(nodes, root) < 32);  // RTM_STACK_SIZE in scene_access.glsl

    std::vector<glm::vec4> texels;
    for (const BvhNode& n : nodes) {
        texels.emplace_back(n.bounds.min, static_cast<float>(n.leftOrFirst));
        texels.emplace_back(n.bounds.max, static_cast<float>(n.count));
    }
    CHECK(validateBvh(texels, static_cast<int>(root), 1, static_cast<uint32_t>(triCount), [&](uint32_t t) {
        AABB b;
        for (int k = 0; k < 3; ++k) b.grow(glm::vec3(verts[static_cast<size_t>(triangles[t][k])]));
        return b;
    }));

    std::uniform_real_distribution<float> U(-1.0f, 1.0f);
    int mismatches = 0;
    for (int i = 0; i < 2000; ++i) {
        const glm::vec3 o(U(rng) * 3.0f, U(rng) * 3.0f, U(rng) * 3.0f);
        const glm::vec3 d = glm::normalize(glm::vec3(U(rng), U(rng), U(rng)) + glm::vec3(1e-3f));
        Hit bvh;
        traverse(texels, static_cast<int>(root), o, d, bvh, [&](int first, int count) {
            for (int t = first; t < first + count; ++t) {
                float tt;
                const glm::vec4 tri = triangles[static_cast<size_t>(t)];
                if (intersectTri(o, d, verts[I(tri.x)], verts[I(tri.y)], verts[I(tri.z)], bvh.t, tt)) bvh.t = tt;
            }
        });
        float brute = kInf;
        for (int t = 1; t <= triCount; ++t) {
            float tt;
            const glm::vec4 tri = before[static_cast<size_t>(t)];
            if (intersectTri(o, d, verts[I(tri.x)], verts[I(tri.y)], verts[I(tri.z)], brute, tt)) brute = tt;
        }
        if (std::abs(bvh.t - brute) > 1e-4f * std::max(1.0f, brute)) ++mismatches;
    }
    CHECK(mismatches == 0);
}

TEST(sah_blas_random_soup) {
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> U(-2.0f, 2.0f), S(-0.05f, 0.05f);
    const int kTris = 20000;
    std::vector<glm::vec4> verts(3);  // dummy mesh's vertices
    for (int t = 0; t < kTris; ++t) {
        const glm::vec3 c(U(rng), U(rng), U(rng));
        for (int k = 0; k < 3; ++k) verts.emplace_back(c + glm::vec3(S(rng), S(rng), S(rng)), 0.0f);
    }
    checkBlasOnSoup(verts, kTris, rng);
}

TEST(sah_blas_degenerate_inputs) {
    std::mt19937 rng(7);
    // 300 identical triangles: no split plane exists, must still be a valid (big) leaf.
    std::vector<glm::vec4> same(3);
    for (int t = 0; t < 300; ++t) {
        same.emplace_back(0.0f, 0.0f, 0.0f, 0.0f);
        same.emplace_back(1.0f, 0.0f, 0.0f, 0.0f);
        same.emplace_back(0.0f, 1.0f, 0.0f, 0.0f);
    }
    checkBlasOnSoup(same, 300, rng);
    // A long thin strip along X (deep tree on one axis) + a single triangle.
    std::vector<glm::vec4> strip(3);
    for (int t = 0; t < 5000; ++t) {
        const float x = static_cast<float>(t) * 0.01f - 25.0f;
        strip.emplace_back(x, 0.0f, 0.0f, 0.0f);
        strip.emplace_back(x + 0.01f, 0.0f, 0.0f, 0.0f);
        strip.emplace_back(x, 0.2f, 0.1f, 0.0f);
    }
    checkBlasOnSoup(strip, 5000, rng);
    checkBlasOnSoup(std::vector<glm::vec4>(strip.begin(), strip.begin() + 6), 1, rng);
}

TEST(gallery_layout) {
    const Scene s = makeGallery();
    int pedestals = 0, exhibits = 0;
    for (const Instance& i : s.instances) {
        exhibits += i.exhibit ? 1 : 0;
        pedestals += s.meshes[static_cast<size_t>(i.mesh)].name == "pedestal" ? 1 : 0;
    }
    CHECK(exhibits == 7);
    CHECK(pedestals == 6);
    // Every exhibit inside the hallway and not intersecting a wall.
    for (const Instance& i : s.instances) {
        if (!i.exhibit) continue;
        const AABB w = s.meshes[static_cast<size_t>(i.mesh)].bounds.transformed(i.transform.matrix());
        CHECK(w.min.x > -kHallHalfWidth && w.max.x < kHallHalfWidth);
        CHECK(w.min.z > -kHallHalfLength && w.max.z < kHallHalfLength);
    }
}

TEST(fit_to_slot) {
    // A 2 x 4 x 1 model with an off-centre origin must land bottom-centre on the slot,
    // scaled so its largest side equals the slot's largest side.
    AABB b;
    b.grow({3.0f, 5.0f, -1.0f});
    b.grow({5.0f, 9.0f, 0.0f});
    for (const ExhibitSlot& slot : kExhibits) {
        const AABB w = b.transformed(fitToSlot(b, slot).matrix());
        const glm::vec3 e = w.extent();
        const float slotMax = std::max({slot.size.x, slot.size.y, slot.size.z});
        CHECK(std::abs(e.y - slotMax) < 1e-4f);  // height (4) is the model's largest side
        CHECK(std::abs(w.min.y - slot.position.y) < 1e-4f);
        CHECK(std::abs(w.center().x - slot.position.x) < 1e-4f);
        CHECK(std::abs(w.center().z - slot.position.z) < 1e-4f);
    }
}

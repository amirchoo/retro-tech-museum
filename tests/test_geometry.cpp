#include "test.h"
#include "arcade/neon_relay.h"
#include "geometry/obj_loader.h"
#include "geometry/qem.h"
#include "scene/exhibit_interaction.h"
#include "scene/gallery.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <sstream>
#include <utility>

using namespace rtm;

TEST(obj_negative_indices_and_generated_normals) {
    std::istringstream obj(R"(
v 0 0 0
v 1 0 0
v 1 1 0
v 0 1 0
vt 0 0
vt 1 0
vt 1 1
vt 0 1
usemtl panel
f -4/-4 -3/-3 -2/-2 -1/-1 # triangulate
usemtl trim
f 1/1 3/3 4/4
)");
    Scene scene;
    CHECK(loadObj(scene, obj, "models/test.obj") == 0);
    if (scene.meshes.empty()) return;
    const auto& mesh = scene.meshes.front();
    CHECK(mesh.vertices.size() == 4);
    CHECK((mesh.indices == std::vector<uint32_t>{0, 1, 2, 0, 2, 3, 0, 2, 3}));
    CHECK(mesh.submeshes.size() == 2);
    CHECK(scene.materials.size() == 2);
    CHECK(mesh.bounds.valid());
    for (const auto& vertex : mesh.vertices) {
        CHECK(vertex.normal == glm::vec3(0, 0, 1));
        CHECK(vertex.tangent == glm::vec4(1, 0, 0, 1));
    }
    std::istringstream invalid("v 0 0 0\nf 1 2 3\n");
    CHECK(loadObj(scene, invalid, "models/bad.obj") == -1);
    CHECK(scene.meshes.size() == 1);
    CHECK(scene.materials.size() == 2);
}

TEST(qem_reduces_sphere_and_preserves_closed_surface) {
    Mesh sphere;
    const std::array<glm::vec3, 6> axes = {{
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
    }};
    for (const auto& p : axes) {
        Vertex v;
        v.position = v.normal = p;
        sphere.vertices.push_back(v);
    }
    sphere.indices = {2,4,0, 2,1,4, 2,5,1, 2,0,5, 3,0,4, 3,4,1, 3,1,5, 3,5,0};
    for (int level = 0; level < 3; ++level) {
        std::map<std::pair<uint32_t, uint32_t>, uint32_t> midpoints;
        const auto midpoint = [&](uint32_t a, uint32_t b) {
            const auto [entry, inserted] = midpoints.emplace(std::minmax(a, b),
                                                            static_cast<uint32_t>(sphere.vertices.size()));
            if (inserted) {
                Vertex v;
                v.position = v.normal = glm::normalize(sphere.vertices[a].position + sphere.vertices[b].position);
                sphere.vertices.push_back(v);
            }
            return entry->second;
        };
        std::vector<uint32_t> next;
        for (size_t i = 0; i < sphere.indices.size(); i += 3) {
            const auto a = sphere.indices[i], b = sphere.indices[i + 1], c = sphere.indices[i + 2];
            const auto ab = midpoint(a, b), bc = midpoint(b, c), ca = midpoint(c, a);
            next.insert(next.end(), {a, ab, ca, ab, b, bc, bc, c, ca, ab, bc, ca});
        }
        sphere.indices = std::move(next);
    }
    sphere.submeshes.push_back({0, static_cast<uint32_t>(sphere.indices.size()), 7});
    sphere.computeBounds();

    const Mesh lod = decimate(sphere, 0.25f);
    CHECK(lod.triangleCount() == sphere.triangleCount() / 4);
    CHECK(lod.bounds.valid());
    for (int axis = 0; axis < 3; ++axis) {
        CHECK(std::abs(lod.bounds.min[axis] - sphere.bounds.min[axis]) < 0.05f);
        CHECK(std::abs(lod.bounds.max[axis] - sphere.bounds.max[axis]) < 0.05f);
    }
    CHECK(lod.submeshes.size() == 1);
    if (!lod.submeshes.empty()) CHECK(lod.submeshes[0].material == 7);

    std::map<std::pair<uint32_t, uint32_t>, int> edgeUses;
    for (size_t i = 0; i < lod.indices.size(); i += 3) {
        for (size_t j = 0; j < 3; ++j) {
            const auto a = lod.indices[i + j], b = lod.indices[i + (j + 1) % 3];
            CHECK(a < lod.vertices.size() && b < lod.vertices.size() && a != b);
            ++edgeUses[std::minmax(a, b)];
        }
    }
    for (const auto& edge : edgeUses) CHECK(edge.second == 2);
}

TEST(neon_relay_collects_sparks_jumps_hurdles_and_preserves_best_score) {
    NeonRelay game;
    game.start();
    game.update(1.65f);
    CHECK(game.distance() == 1);
    CHECK(game.score() == 50);

    const auto hurdle = std::find(game.tiles().begin(), game.tiles().end(), TrackTile::Hurdle);
    CHECK(hurdle != game.tiles().end());
    game.move(static_cast<int>(hurdle - game.tiles().begin()) - game.lane());
    game.update(1.31f);
    game.jump();
    game.update(0.32f);
    CHECK(game.distance() == 2);
    CHECK(game.score() == 80);
    CHECK(game.running());

    game.start();
    CHECK(game.best() == 80);
    CHECK(game.score() == 0);
    game.move(-1);
    game.update(1.65f);
    CHECK(game.crashed());
    CHECK(!game.running());
}

TEST(gallery_information_stands_are_clickable) {
    const Scene gallery = makeGallery();
    std::array<int, kExhibits.size()> stands{};
    for (size_t i = 0; i < gallery.instances.size(); ++i) {
        const auto& stand = gallery.instances[i];
        if (stand.exhibitLabel < 0) continue;
        const size_t slot = static_cast<size_t>(stand.exhibitLabel);
        CHECK(slot < stands.size());
        if (slot >= stands.size()) continue;
        ++stands[slot];
        const auto face = stand.transform.rotation * glm::vec3(0, 0, 1);
        const auto origin = stand.transform.position + glm::vec3(0, 0.95f, 0) + 0.22f * face;
        CHECK(pickSurface(gallery, origin, -face) == static_cast<int>(i));
        CHECK(pickExhibit(gallery, origin, -face) == -1);
    }
    for (int count : stands) CHECK(count == 1);
}

TEST(exhibit_picking_respects_visibility_and_scale) {
    Scene scene;
    Mesh triangle;
    triangle.vertices.resize(3);
    triangle.vertices[0].position = {-1, -1, 0};
    triangle.vertices[1].position = {1, -1, 0};
    triangle.vertices[2].position = {0, 1, 0};
    triangle.indices = {0, 1, 2};
    triangle.computeBounds();
    scene.meshes.push_back(triangle);

    Instance near{"Near exhibit", 0, {}, true};
    near.transform.position.z = -3.0f;
    near.transform.scale = {2.0f, 0.5f, 0.25f};
    Instance far{"Far exhibit", 0, {}, true};
    far.transform.position.z = -5.0f;
    scene.instances = {far, near};
    CHECK(pickExhibit(scene, {0, 0, 0}, {0, 0, -1}) == 1);
    CHECK(pickExhibit(scene, {0, 0, 0}, {0, 1, 0}) == -1);
    scene.instances[1].exhibit = false;
    CHECK(pickExhibit(scene, {0, 0, 0}, {0, 0, -1}) == -1);

    ExhibitInspection inspection;
    inspection.open(scene, 0, true);
    inspection.setAngle(0.0f, 0.0f);
    CHECK(inspection.eye(1.0f).z < inspection.center.z);
    CHECK(glm::distance(inspection.eye(0.5f), inspection.center) >
          glm::distance(inspection.eye(1.0f), inspection.center));
}

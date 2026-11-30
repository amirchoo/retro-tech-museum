#include "geometry/qem.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <queue>
#include <set>
#include <tuple>

namespace rtm {
namespace {

using Id = uint32_t;

struct Node {
    Vertex vertex;
    glm::dmat4 quadric{0.0};
    std::set<Id> faces;
    unsigned revision = 0;
    bool locked = false;
};

struct Face {
    std::array<Id, 3> vertices;
    size_t group;
    bool alive = true;
};

struct Candidate {
    Id a, b;
    unsigned revA, revB;
    glm::dvec3 point;
    double cost;
    bool operator<(const Candidate& other) const {
        return std::tie(cost, a, b) > std::tie(other.cost, other.a, other.b);
    }
};

glm::dvec3 position(const Node& node) { return glm::dvec3(node.vertex.position); }

glm::dmat4 planeQuadric(glm::dvec3 normal, glm::dvec3 point, double weight = 1) {
    const auto length = glm::length(normal);
    if (length == 0) return glm::dmat4(0);
    normal /= length;
    const glm::dvec4 plane(normal, -glm::dot(normal, point));
    return weight * glm::outerProduct(plane, plane);
}

void normalize(glm::vec3& value) {
    const float length = glm::length(value);
    if (length > 0) value /= length;
}

}  // namespace

Mesh decimate(const Mesh& mesh, float ratio) {
    if (!std::isfinite(ratio) || ratio >= 1 || mesh.triangleCount() <= 1 ||
        mesh.indices.size() % 3 != 0) return mesh;

    std::vector<SubMesh> groups = mesh.submeshes;
    if (groups.empty()) groups.push_back({0, static_cast<Id>(mesh.indices.size()), 0});
    std::vector<Node> nodes(mesh.vertices.size());
    std::vector<Face> faces;
    using Edge = std::pair<Id, Id>;
    std::map<Edge, std::vector<Id>> edges;
    for (size_t i = 0; i < nodes.size(); ++i) nodes[i].vertex = mesh.vertices[i];

    for (size_t g = 0; g < groups.size(); ++g) {
        const auto& group = groups[g];
        if (group.firstIndex != faces.size() * 3 || group.indexCount % 3 ||
            size_t(group.firstIndex) + group.indexCount > mesh.indices.size()) return mesh;
        for (size_t i = group.firstIndex; i < size_t(group.firstIndex) + group.indexCount; i += 3) {
            const std::array<Id, 3> ids = {mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]};
            if (*std::max_element(ids.begin(), ids.end()) >= nodes.size() ||
                ids[0] == ids[1] || ids[1] == ids[2] || ids[2] == ids[0]) return mesh;
            const auto a = position(nodes[ids[0]]);
            const auto normal = glm::cross(position(nodes[ids[1]]) - a, position(nodes[ids[2]]) - a);
            const auto quadric = planeQuadric(normal, a);
            const Id face = static_cast<Id>(faces.size());
            for (size_t j = 0; j < 3; ++j) {
                nodes[ids[j]].quadric += quadric;
                nodes[ids[j]].faces.insert(face);
                edges[std::minmax(ids[j], ids[(j + 1) % 3])].push_back(face);
            }
            faces.push_back({ids, g});
        }
    }
    if (faces.size() != mesh.triangleCount()) return mesh;

    std::map<std::tuple<float, float, float>, Id> positions;
    for (Id id = 0; id < nodes.size(); ++id) {
        const auto p = nodes[id].vertex.position;
        const auto [found, inserted] = positions.emplace(std::make_tuple(p.x, p.y, p.z), id);
        if (!inserted) nodes[id].locked = nodes[found->second].locked = true;
        if (nodes[id].faces.empty()) continue;
        const auto group = faces[*nodes[id].faces.begin()].group;
        for (auto face : nodes[id].faces) {
            if (faces[face].group != group) nodes[id].locked = true;
        }
    }
    for (const auto& [edge, uses] : edges) {
        auto& a = nodes[edge.first];
        auto& b = nodes[edge.second];
        if (uses.size() > 2) a.locked = b.locked = true;
        if (uses.size() != 1) continue;
        const auto& ids = faces[uses.front()].vertices;
        const auto p = position(a);
        const auto direction = position(b) - p;
        const auto normal = glm::cross(position(nodes[ids[1]]) - position(nodes[ids[0]]),
                                       position(nodes[ids[2]]) - position(nodes[ids[0]]));
        const auto penalty = planeQuadric(glm::cross(direction, normal), p, 100);
        a.quadric += penalty;
        b.quadric += penalty;
    }

    std::priority_queue<Candidate> queue;
    auto enqueue = [&](Id x, Id y) {
        const auto [a, b] = std::minmax(x, y);
        if (nodes[a].locked || nodes[b].locked) return;
        const auto q = nodes[a].quadric + nodes[b].quadric;
        const glm::dmat3 system(q);
        auto point = 0.5 * (position(nodes[a]) + position(nodes[b]));
        if (std::abs(glm::determinant(system)) > 1e-12) {
            point = glm::inverse(system) * -glm::dvec3(q[3]);
        }
        const glm::dvec4 p(point, 1);
        const auto cost = glm::dot(p, q * p);
        if (std::isfinite(cost)) queue.push({a, b, nodes[a].revision, nodes[b].revision, point, cost});
    };
    for (const auto& [edge, uses] : edges) enqueue(edge.first, edge.second);

    const size_t target = std::max<size_t>(1, static_cast<size_t>(faces.size() * double(std::max(0.0f, ratio))));
    size_t remaining = faces.size();
    while (remaining > target && !queue.empty()) {
        const auto c = queue.top();
        queue.pop();
        auto& a = nodes[c.a];
        auto& b = nodes[c.b];
        if (a.revision != c.revA || b.revision != c.revB) continue;

        const auto neighbors = [&](Id id) {
            std::map<Id, unsigned> result;
            for (auto face : nodes[id].faces)
                for (auto v : faces[face].vertices)
                    if (v != id) ++result[v];
            return result;
        };
        const auto adjacentA = neighbors(c.a);
        const auto adjacentB = neighbors(c.b);
        const auto edge = adjacentA.find(c.b);
        if (edge == adjacentA.end() || edge->second > 2 || remaining - edge->second < target) continue;
        const auto boundary = [](const auto& neighbors) {
            return std::any_of(neighbors.begin(), neighbors.end(), [](const auto& e) { return e.second == 1; });
        };
        const bool boundaryA = boundary(adjacentA);
        const bool boundaryB = boundary(adjacentB);
        if (boundaryA != boundaryB || (edge->second == 2 && boundaryA)) continue;
        unsigned common = 0;
        for (const auto& [v, count] : adjacentA) common += static_cast<unsigned>(adjacentB.count(v));
        if (common != edge->second) continue;

        std::set<Id> affected = a.faces;
        affected.insert(b.faces.begin(), b.faces.end());
        if (affected.size() == edge->second) continue;
        std::set<std::array<Id, 3>> survivors;
        bool valid = true;
        for (auto id : affected) {
            auto ids = faces[id].vertices;
            const auto oldNormal = glm::cross(position(nodes[ids[1]]) - position(nodes[ids[0]]),
                                              position(nodes[ids[2]]) - position(nodes[ids[0]]));
            if (a.faces.count(id) && b.faces.count(id)) continue;
            std::array<glm::dvec3, 3> points;
            for (size_t i = 0; i < ids.size(); ++i) {
                if (ids[i] == c.b) ids[i] = c.a;
                points[i] = ids[i] == c.a ? c.point : position(nodes[ids[i]]);
            }
            std::sort(ids.begin(), ids.end());
            const auto normal = glm::cross(points[1] - points[0], points[2] - points[0]);
            if (!survivors.insert(ids).second || glm::dot(oldNormal, normal) <= 0) {
                valid = false;
                break;
            }
        }
        if (!valid) continue;

        const auto direction = position(b) - position(a);
        const double length2 = glm::dot(direction, direction);
        const float mix = length2 > 0 ? static_cast<float>(std::clamp(
            glm::dot(c.point - position(a), direction) / length2, 0.0, 1.0)) : 0.5f;
        a.vertex.position = glm::vec3(c.point);
        a.vertex.normal = glm::mix(a.vertex.normal, b.vertex.normal, mix);
        normalize(a.vertex.normal);
        a.vertex.uv = glm::mix(a.vertex.uv, b.vertex.uv, mix);
        auto tangent = glm::mix(glm::vec3(a.vertex.tangent), glm::vec3(b.vertex.tangent), mix);
        tangent -= glm::dot(tangent, a.vertex.normal) * a.vertex.normal;
        normalize(tangent);
        a.vertex.tangent = glm::vec4(tangent, mix < 0.5f ? a.vertex.tangent.w : b.vertex.tangent.w);
        a.quadric += b.quadric;
        std::set<Id> changed{c.a, c.b};
        for (auto id : affected) {
            auto& face = faces[id];
            for (auto v : face.vertices) {
                nodes[v].faces.erase(id);
                changed.insert(v);
            }
            if (std::count(face.vertices.begin(), face.vertices.end(), c.a) &&
                std::count(face.vertices.begin(), face.vertices.end(), c.b)) {
                face.alive = false;
                --remaining;
            } else {
                std::replace(face.vertices.begin(), face.vertices.end(), c.b, c.a);
                for (auto v : face.vertices) nodes[v].faces.insert(id);
            }
        }
        for (auto v : changed) ++nodes[v].revision;
        std::set<Edge> refresh;
        for (auto v : changed) {
            for (auto face : nodes[v].faces) {
                for (auto neighbor : faces[face].vertices) {
                    if (neighbor != v) refresh.insert(std::minmax(v, neighbor));
                }
            }
        }
        for (const auto& [x, y] : refresh) enqueue(x, y);
    }

    Mesh result;
    result.name = mesh.name;
    std::vector<Id> remap(nodes.size(), UINT32_MAX);
    size_t faceIndex = 0;
    for (size_t i = 0; i < groups.size(); ++i) {
        SubMesh group{static_cast<Id>(result.indices.size()), 0, groups[i].material};
        for (; faceIndex < faces.size() && faces[faceIndex].group == i; ++faceIndex) {
            const auto& face = faces[faceIndex];
            if (!face.alive) continue;
            for (auto v : face.vertices) {
                if (remap[v] == UINT32_MAX) {
                    remap[v] = static_cast<Id>(result.vertices.size());
                    result.vertices.push_back(nodes[v].vertex);
                }
                result.indices.push_back(remap[v]);
            }
            group.indexCount += 3;
        }
        if (group.indexCount) result.submeshes.push_back(group);
    }
    result.computeBounds();
    return result;
}

}  // namespace rtm

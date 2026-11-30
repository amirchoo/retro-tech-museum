#include "geometry/obj_loader.h"
#include "core/shader.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace rtm {
namespace {

namespace fs = std::filesystem;
using Corner = std::array<int, 3>;

std::string remainder(std::istringstream& line) {
    std::string value;
    std::getline(line >> std::ws, value);
    const auto end = value.find_last_not_of(" \t\r");
    return end == std::string::npos ? std::string{} : value.substr(0, end + 1);
}

std::istringstream fields(std::string line) {
    const auto comment = line.find('#');
    if (comment != std::string::npos) line.resize(comment);
    return std::istringstream(std::move(line));
}

bool assetRelative(const fs::path& path) {
    return !path.empty() && !path.has_root_path() && *path.begin() != "..";
}

int textureIndex(std::vector<std::string>& textures, const fs::path& parent,
                 const std::string& name) {
    if (name.empty()) return -1;
    const auto path = (parent / fs::path(name)).lexically_normal();
    if (!assetRelative(path)) return -1;
    const auto relative = path.generic_string();
    const auto found = std::find(textures.begin(), textures.end(), relative);
    if (found != textures.end()) return static_cast<int>(found - textures.begin());
    textures.push_back(relative);
    return static_cast<int>(textures.size() - 1);
}

void readMaterials(const fs::path& path, std::map<std::string, Material>& materials,
                   std::vector<std::string>& textures) {
    if (!assetRelative(path)) return;
    std::ifstream input(assetPath(path.generic_string()));
    Material* material = nullptr;
    for (std::string raw; std::getline(input, raw);) {
        auto line = fields(std::move(raw));
        std::string key;
        line >> key;
        if (key == "newmtl") {
            const auto name = remainder(line);
            material = &materials[name];
            *material = Material{};
            material->name = name;
        } else if (material) {
            if (key == "Kd") line >> material->baseColor.r >> material->baseColor.g >> material->baseColor.b;
            if (key == "Ke") line >> material->emission.r >> material->emission.g >> material->emission.b;
            if (key == "Pr") line >> material->roughness;
            if (key == "Pm") line >> material->metallic;
            if (key == "Ni") line >> material->ior;
            if (key == "d" || key == "Tr") {
                float value;
                if (line >> value) material->transmission = std::clamp(key == "d" ? 1.0f - value : value, 0.0f, 1.0f);
            }
            if (key == "map_Kd") {
                material->baseColorTex = textureIndex(textures, path.parent_path(), remainder(line));
            }
            if (key == "map_Pr") {
                material->roughnessTex = textureIndex(textures, path.parent_path(), remainder(line));
            }
            if (key == "map_Pm") {
                material->metallicTex = textureIndex(textures, path.parent_path(), remainder(line));
            }
            if (key == "map_d") {
                material->alphaMaskTex = textureIndex(textures, path.parent_path(), remainder(line));
            }
            if (key == "map_Bump" || key == "map_bump" || key == "bump" || key == "norm") {
                std::string name = remainder(line);
                if (name.rfind("-bm ", 0) == 0) {
                    std::istringstream options(name);
                    std::string option;
                    float strength;
                    options >> option >> strength;
                    name = remainder(options);
                }
                material->normalTex = textureIndex(textures, path.parent_path(), name);
            }
        }
    }
}

bool parseCorner(const std::string& token, const std::array<int, 3>& counts, Corner& result) {
    result = {-1, -1, -1};
    size_t begin = 0;
    for (size_t part = 0; part < result.size(); ++part) {
        const auto slash = token.find('/', begin);
        const auto end = slash == std::string::npos ? token.size() : slash;
        if (begin != end) {
            int value = 0;
            const auto parsed = std::from_chars(token.data() + begin, token.data() + end, value);
            if (parsed.ec != std::errc{} || parsed.ptr != token.data() + end || value == 0) return false;
            const int index = value > 0 ? value - 1 : counts[part] + value;
            if (index < 0 || index >= counts[part]) return false;
            result[part] = index;
        }
        if (slash == std::string::npos) return result[0] >= 0;
        begin = slash + 1;
    }
    return false;
}

glm::vec3 unit(glm::vec3 value, glm::vec3 fallback) {
    const float length = glm::length(value);
    return std::isfinite(length) && length > 1e-12f ? value / length : fallback;
}

}  // namespace

int loadObj(Scene& scene, const std::string& assetRelativePath) {
    const auto path = fs::path(assetRelativePath).lexically_normal();
    if (!assetRelative(path)) return -1;
    std::ifstream input(assetPath(path.generic_string()));
    return input ? loadObj(scene, input, path.generic_string()) : -1;
}

int loadObj(Scene& scene, std::istream& input, const std::string& assetRelativePath) {
    const fs::path path = fs::path(assetRelativePath).lexically_normal();
    if (!assetRelative(path)) return -1;
    Mesh mesh;
    mesh.name = path.stem().string();
    std::vector<glm::vec3> positions, normals;
    std::vector<glm::vec2> uvs;
    std::map<Corner, uint32_t> vertexIndices;
    std::vector<Corner> corners;
    std::map<std::string, Material> library;
    std::vector<std::string> textures = scene.texturePaths;
    std::vector<std::string> groupMaterials;
    std::string currentMaterial;
    bool startGroup = true;

    for (std::string raw; std::getline(input, raw);) {
        auto line = fields(std::move(raw));
        std::string key;
        line >> key;
        if (key == "v" || key == "vn") {
            glm::vec3 value;
            if (!(line >> value.x >> value.y >> value.z)) return -1;
            (key == "v" ? positions : normals).push_back(value);
        } else if (key == "vt") {
            glm::vec2 value;
            if (!(line >> value.x >> value.y)) return -1;
            uvs.push_back(value);
        } else if (key == "mtllib") {
            const auto name = remainder(line);
            if (!name.empty()) readMaterials((path.parent_path() / name).lexically_normal(), library, textures);
        } else if (key == "usemtl") {
            currentMaterial = remainder(line);
            startGroup = true;
        } else if (key == "f") {
            const std::array<int, 3> counts = {static_cast<int>(positions.size()),
                static_cast<int>(uvs.size()), static_cast<int>(normals.size())};
            std::vector<uint32_t> face;
            for (std::string token; line >> token;) {
                Corner corner;
                if (!parseCorner(token, counts, corner)) return -1;
                const auto [entry, inserted] = vertexIndices.emplace(corner, static_cast<uint32_t>(corners.size()));
                if (inserted) corners.push_back(corner);
                face.push_back(entry->second);
            }
            if (face.size() < 3) return -1;
            if (startGroup) {
                mesh.submeshes.push_back({static_cast<uint32_t>(mesh.indices.size()), 0, 0});
                groupMaterials.push_back(currentMaterial);
                startGroup = false;
            }
            for (size_t i = 1; i + 1 < face.size(); ++i) {
                mesh.indices.insert(mesh.indices.end(), {face[0], face[i], face[i + 1]});
                mesh.submeshes.back().indexCount += 3;
            }
        }
    }
    if (input.bad() || mesh.indices.empty()) return -1;

    mesh.vertices.resize(corners.size());
    for (size_t i = 0; i < corners.size(); ++i) {
        const auto& c = corners[i];
        mesh.vertices[i].position = positions[c[0]];
        if (c[1] >= 0) mesh.vertices[i].uv = uvs[c[1]];
    }
    std::vector<glm::vec3> generatedNormals(positions.size(), glm::vec3(0));
    std::vector<glm::vec3> tangents(corners.size(), glm::vec3(0)), bitangents = tangents;
    for (size_t i = 0; i < mesh.indices.size(); i += 3) {
        const std::array<uint32_t, 3> ids = {mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]};
        const auto& a = mesh.vertices[ids[0]];
        const auto& b = mesh.vertices[ids[1]];
        const auto& c = mesh.vertices[ids[2]];
        const auto ab = b.position - a.position;
        const auto ac = c.position - a.position;
        const auto normal = glm::cross(ab, ac);
        for (auto id : ids) generatedNormals[corners[id][0]] += normal;

        const auto u = b.uv - a.uv;
        const auto v = c.uv - a.uv;
        const float det = u.x * v.y - u.y * v.x;
        if (corners[ids[0]][1] < 0 || corners[ids[1]][1] < 0 || corners[ids[2]][1] < 0 ||
            std::abs(det) < 1e-12f) continue;
        for (auto id : ids) {
            tangents[id] += (ab * v.y - ac * u.y) / det;
            bitangents[id] += (ac * u.x - ab * v.x) / det;
        }
    }
    for (size_t i = 0; i < corners.size(); ++i) {
        auto& vertex = mesh.vertices[i];
        const auto& c = corners[i];
        vertex.normal = unit(c[2] >= 0 ? normals[c[2]] : generatedNormals[c[0]], {0, 1, 0});
        const auto tangent = unit(tangents[i] - vertex.normal * glm::dot(vertex.normal, tangents[i]), {0, 0, 0});
        if (glm::dot(tangent, tangent) > 0.0f) {
            const float sign = glm::dot(glm::cross(vertex.normal, tangent), bitangents[i]) < 0 ? -1.0f : 1.0f;
            vertex.tangent = glm::vec4(tangent, sign);
        }
    }

    std::map<std::string, int> materialIndices;
    for (size_t i = 0; i < groupMaterials.size(); ++i) {
        const auto& name = groupMaterials[i];
        const auto [entry, inserted] = materialIndices.emplace(name, static_cast<int>(scene.materials.size()));
        if (inserted) {
            auto& material = library[name];
            material.name = name.empty() ? "OBJ default" : name;
            scene.materials.push_back(std::move(material));
        }
        mesh.submeshes[i].material = entry->second;
    }
    scene.texturePaths = std::move(textures);
    mesh.computeBounds();
    scene.meshes.push_back(std::move(mesh));
    return static_cast<int>(scene.meshes.size() - 1);
}

}  // namespace rtm

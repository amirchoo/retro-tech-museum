#include "scene/gallery.h"
#include "geometry/obj_loader.h"

#include <algorithm>
#include <cmath>
#include <string>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

namespace rtm {

namespace {

constexpr float kRowX = 1.5f;       // pedestal centre distance from the hallway centre line
constexpr float kLeftYaw = 90.0f;   // +Z front turned to face +X (the walkway)
constexpr float kRightYaw = -90.0f;

}  // namespace

// Sizes are rough real-world dimensions; fitToSlot() scales the real model to the largest one.
const std::array<ExhibitSlot, 7> kExhibits = {{
    {"Film camera",    "models/camera/camera.obj",         {0.22f, 0.08f, 0.26f}, {-kRowX, kPedestalHeight,  3.0f}, kLeftYaw,  true,
        "20th-century film photography",
        "A shutter briefly lets light through the lens to expose a frame of film. The film is then developed to reveal the photograph.",
        "Look for the rings around the lens."},
    {"Telephone wall clock", "models/telephone/telephone.obj",   {0.28f, 0.48f, 0.16f}, {-kRowX, kPedestalHeight,  0.0f}, kLeftYaw,  true,
        "Inspired by early 20th-century telephones",
        "This wall clock borrows the shape of a rotary telephone and puts the time where the dial would be.",
        "Look for the clock hands inside the rotary-style face."},
    {"CRT television", "models/television/television.obj", {0.50f, 0.40f, 0.45f}, {-kRowX, kPedestalHeight, -3.0f}, kLeftYaw,  true,
        "Late 20th-century home television",
        "A cathode-ray tube draws a picture by sweeping an electron beam across a coated glass screen.",
        "Turn it sideways to see how much space the tube takes up behind the screen."},
    {"Typewriter",     "models/typewriter/typewriter.obj", {0.45f, 0.22f, 0.40f}, { kRowX, kPedestalHeight,  3.0f}, kRightYaw, true,
        "20th-century office and home writing",
        "Pressing a key swings a metal typebar against an inked ribbon, printing one character on the paper.",
        "Look for the roller that holds the paper at the top."},
    {"Boombox",        "models/boombox/boombox.obj",       {0.60f, 0.32f, 0.16f}, { kRowX, kPedestalHeight,  0.0f}, kRightYaw, true,
        "1980s portable stereo",
        "A boombox combines a radio, cassette player, and built-in speakers so music can be played on the move.",
        "Find the cassette deck between the speakers."},
    {"Vintage radio transceiver", "models/radio/radio.obj",           {0.50f, 0.35f, 0.26f}, { kRowX, kPedestalHeight, -3.0f}, kRightYaw, true,
        "Mid-20th-century field communications",
        "A transceiver combines a transmitter and a receiver in one unit so operators can send and receive radio messages.",
        "Look for the frequency dial on the front panel."},
    {"Arcade cabinet", "models/arcade/arcade.obj",         {0.70f, 1.80f, 0.85f}, { 0.0f,  0.0f,           -6.2f}, 0.0f,      false,
        "Late 1970s and 1980s arcade era",
        "Stand-up cabinets put a screen and controls in one unit for short, often coin-operated games.",
        "Look for the joystick and buttons below the screen."},
}};

namespace {

// Appends a box as a new submesh. inward = normals point into the box (room shell).
// faceMask bit order: +Z, -Z, +X, -X, +Y, -Y.
// tileMetres > 0: UVs are in world metres / tileMetres (textures repeat at real size)
// and tangents are filled for normal mapping. 0 = one 0..1 UV square per face.
void addBox(Mesh& mesh, glm::vec3 mn, glm::vec3 mx, bool inward, int material, unsigned faceMask = 0x3F,
            float tileMetres = 0.0f) {
    const glm::vec3 c[8] = {
        {mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z},
        {mn.x, mn.y, mx.z}, {mx.x, mn.y, mx.z}, {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z},
    };
    struct Face { int a, b, cc, d; glm::vec3 n; };
    const Face faces[6] = {
        {4, 5, 6, 7, {0, 0, 1}},  {1, 0, 3, 2, {0, 0, -1}}, {5, 1, 2, 6, {1, 0, 0}},
        {0, 4, 7, 3, {-1, 0, 0}}, {7, 6, 2, 3, {0, 1, 0}},  {0, 1, 5, 4, {0, -1, 0}},
    };
    const glm::vec2 uv[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};

    SubMesh sm;
    sm.firstIndex = static_cast<uint32_t>(mesh.indices.size());
    sm.material = material;
    for (int f = 0; f < 6; ++f) {
        if (!(faceMask & (1u << f))) continue;
        const Face& face = faces[f];
        const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
        const int ids[4] = {face.a, face.b, face.cc, face.d};
        const glm::vec3 n = inward ? -face.n : face.n;
        const glm::vec3 uDir = c[face.b] - c[face.a];  // uv (0,0) -> (1,0)
        const glm::vec3 vDir = c[face.d] - c[face.a];  // uv (0,0) -> (0,1)
        const glm::vec2 uvScale = tileMetres > 0.0f
            ? glm::vec2(glm::length(uDir), glm::length(vDir)) / tileMetres
            : glm::vec2(1.0f);
        glm::vec4 tangent(0.0f);
        if (tileMetres > 0.0f) {
            const glm::vec3 t = glm::normalize(uDir);
            tangent = glm::vec4(t, glm::dot(glm::cross(n, t), vDir) < 0.0f ? -1.0f : 1.0f);
        }
        for (int i = 0; i < 4; ++i) {
            Vertex v;
            v.position = c[ids[i]];
            v.normal = n;
            v.uv = uv[i] * uvScale;
            v.tangent = tangent;
            mesh.vertices.push_back(v);
        }
        if (!inward) mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        else         mesh.indices.insert(mesh.indices.end(), {base, base + 2, base + 1, base, base + 3, base + 2});
    }
    sm.indexCount = static_cast<uint32_t>(mesh.indices.size()) - sm.firstIndex;
    mesh.submeshes.push_back(sm);
}

// Appends one quad (two triangles) with a shared normal/tangent. Winding is fixed up so the
// front face always agrees with n (CCW front faces).
void pushQuad(Mesh& mesh, const glm::vec3 p[4], const glm::vec2 uv[4], glm::vec3 n, glm::vec4 tangent) {
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    for (int i = 0; i < 4; ++i) {
        Vertex v;
        v.position = p[i];
        v.normal = n;
        v.uv = uv[i];
        v.tangent = tangent;
        mesh.vertices.push_back(v);
    }
    if (glm::dot(glm::cross(p[1] - p[0], p[2] - p[0]), n) >= 0.0f)
        mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    else
        mesh.indices.insert(mesh.indices.end(), {base, base + 2, base + 1, base, base + 3, base + 2});
}

// Appends a regular n-sided prism (optionally tapered) centred on the Y axis, flat sides facing
// +-X and +-Z. Apothem = centre-to-flat distance. Sides and top are separate submeshes so they
// can use different materials; no bottom face (everything sits on something). UVs are in metres
// divided by the tile size, with tangents for normal maps.
void addPrism(Mesh& mesh, int sides, float y0, float y1, float apothem0, float apothem1,
              int sideMat, float sideTile, int topMat, float topTile) {
    const float pi = glm::pi<float>();
    const float toCorner = 1.0f / std::cos(pi / static_cast<float>(sides));
    auto corner = [&](int i, float apothem, float y) {
        const float a = 2.0f * pi * static_cast<float>(i) / static_cast<float>(sides) + pi / static_cast<float>(sides);
        return glm::vec3(std::cos(a) * apothem * toCorner, y, std::sin(a) * apothem * toCorner);
    };

    SubMesh side;
    side.firstIndex = static_cast<uint32_t>(mesh.indices.size());
    side.material = sideMat;
    for (int i = 0; i < sides; ++i) {
        const glm::vec3 b0 = corner(i, apothem0, y0), b1 = corner(i + 1, apothem0, y0);
        const glm::vec3 t0 = corner(i, apothem1, y1), t1 = corner(i + 1, apothem1, y1);
        const glm::vec3 along = b1 - b0;
        const glm::vec3 up = 0.5f * ((t0 + t1) - (b0 + b1));
        glm::vec3 n = glm::normalize(glm::cross(along, up));
        const glm::vec3 mid = 0.5f * (b0 + b1);
        if (glm::dot(n, glm::vec3(mid.x, 0.0f, mid.z)) < 0.0f) n = -n;
        const glm::vec3 t = glm::normalize(along);
        const glm::vec4 tangent(t, glm::dot(glm::cross(n, t), up) < 0.0f ? -1.0f : 1.0f);

        // u runs around the perimeter, v up the (slanted) face; top edge centred on the bottom one.
        const float eBottom = glm::length(along), eTop = glm::length(t1 - t0);
        const float u0 = static_cast<float>(i) * eBottom, uMid = u0 + 0.5f * eBottom;
        const float v1 = glm::length(up);
        const glm::vec3 p[4] = {b0, b1, t1, t0};
        const glm::vec2 uv[4] = {
            glm::vec2(u0, 0.0f) / sideTile, glm::vec2(u0 + eBottom, 0.0f) / sideTile,
            glm::vec2(uMid + 0.5f * eTop, v1) / sideTile, glm::vec2(uMid - 0.5f * eTop, v1) / sideTile,
        };
        pushQuad(mesh, p, uv, n, tangent);
    }
    side.indexCount = static_cast<uint32_t>(mesh.indices.size()) - side.firstIndex;
    mesh.submeshes.push_back(side);

    if (topMat >= 0) {
        // Top: triangle fan. uv = (x, -z) / tile, so tangent +X with w = +1 for normal +Y.
        SubMesh top;
        top.firstIndex = static_cast<uint32_t>(mesh.indices.size());
        top.material = topMat;
        const uint32_t centre = static_cast<uint32_t>(mesh.vertices.size());
        for (int i = -1; i < sides; ++i) {
            Vertex v;
            v.position = i < 0 ? glm::vec3(0.0f, y1, 0.0f) : corner(i, apothem1, y1);
            v.normal = {0.0f, 1.0f, 0.0f};
            v.uv = glm::vec2(v.position.x, -v.position.z) / topTile;
            v.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
            mesh.vertices.push_back(v);
        }
        for (int i = 0; i < sides; ++i) {
            const uint32_t a = centre + 1 + static_cast<uint32_t>(i);
            const uint32_t b = centre + 1 + static_cast<uint32_t>((i + 1) % sides);
            // Corners go +X -> +Z (clockwise seen from above), so CCW-from-above is centre, b, a.
            mesh.indices.insert(mesh.indices.end(), {centre, b, a});
        }
        top.indexCount = static_cast<uint32_t>(mesh.indices.size()) - top.firstIndex;
        mesh.submeshes.push_back(top);
    }
}

// Appends a flat n-gon facing down (-Y) at height y: the visible underside of a lamp bulb.
void addDiscDown(Mesh& mesh, int sides, float y, float apothem, int material) {
    const float pi = glm::pi<float>();
    const float toCorner = 1.0f / std::cos(pi / static_cast<float>(sides));
    SubMesh sm;
    sm.firstIndex = static_cast<uint32_t>(mesh.indices.size());
    sm.material = material;
    const uint32_t centre = static_cast<uint32_t>(mesh.vertices.size());
    for (int i = -1; i < sides; ++i) {
        const float a = 2.0f * pi * static_cast<float>(i) / static_cast<float>(sides) + pi / static_cast<float>(sides);
        Vertex v;
        v.position = i < 0 ? glm::vec3(0.0f, y, 0.0f)
                           : glm::vec3(std::cos(a) * apothem * toCorner, y, std::sin(a) * apothem * toCorner);
        v.normal = {0.0f, -1.0f, 0.0f};
        v.uv = glm::vec2(v.position.x, v.position.z);
        v.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
        mesh.vertices.push_back(v);
    }
    for (int i = 0; i < sides; ++i) {
        // Corners run +X -> +Z, which is counter-clockwise seen from below.
        mesh.indices.insert(mesh.indices.end(), {centre, centre + 1 + static_cast<uint32_t>(i),
                                                 centre + 1 + static_cast<uint32_t>((i + 1) % sides)});
    }
    sm.indexCount = static_cast<uint32_t>(mesh.indices.size()) - sm.firstIndex;
    mesh.submeshes.push_back(sm);
}

// Where each exhibit's lamp hangs: straight above it, except the tall arcade, whose lamp
// hangs a little in front so it lights the screen and marquee.
glm::vec3 lampAnchor(const ExhibitSlot& slot) {
    const float zOffset = slot.onPedestal ? 0.0f : 0.6f;
    return {slot.position.x, kHallHeight, slot.position.z + zOffset};
}

int addMaterial(Scene& s, const char* name, glm::vec3 color, float roughness, float metallic = 0.0f) {
    Material m;
    m.name = name;
    m.baseColor = color;
    m.roughness = roughness;
    m.metallic = metallic;
    s.materials.push_back(m);
    return static_cast<int>(s.materials.size() - 1);
}

int addTexture(Scene& s, const std::string& path) {
    s.texturePaths.push_back(path);
    return static_cast<int>(s.texturePaths.size() - 1);
}

// Poly Haven 1K set: textures/<id>/<id>_{diff,rough,nor_gl}_1k.jpg.
// tint multiplies the texture (raster) and its average colour (tracer); 1 = as scanned.
int addTexturedMaterial(Scene& s, const char* name, const std::string& id, glm::vec3 tint = glm::vec3(1.0f)) {
    const std::string dir = "textures/" + id + "/" + id;
    const int m = addMaterial(s, name, tint, 0.6f);
    s.materials[m].baseColorTex = addTexture(s, dir + "_diff_1k.jpg");
    s.materials[m].roughnessTex = addTexture(s, dir + "_rough_1k.jpg");
    s.materials[m].normalTex    = addTexture(s, dir + "_nor_gl_1k.jpg");
    return m;
}

int addMesh(Scene& s, Mesh m) {
    m.computeBounds();
    s.meshes.push_back(std::move(m));
    return static_cast<int>(s.meshes.size() - 1);
}

}  // namespace

Scene makeGallery() {
    Scene s;
    // Tile sizes are the scanned real-world sizes from Poly Haven (see docs/CREDITS.md).
    constexpr float kFloorTile = 3.4f;
    constexpr float kWallTile = 2.1f;
    constexpr float kCeilingTile = 1.5f;
    constexpr float kVeneerTile = 1.0f;
    constexpr float kVelvetTile = 0.28f;
    // Palette: one warm hue family (~25-30 deg) in three value steps - dark walnut walls,
    // honey parquet floor, lightest plank ceiling. The panel scan is a saturated red
    // mahogany (hue 16), so its tint pulls it toward brown and lifts it a little.
    const int floorMat    = addTexturedMaterial(s, "floor: herringbone parquet", "herringbone_parquet");
    const int wallMat     = addTexturedMaterial(s, "wall: wooden panels", "wooden_panels", {1.35f, 2.8f, 3.1f});
    const int ceilingMat  = addTexturedMaterial(s, "ceiling: wood planks", "wood_planks", glm::vec3(1.35f));
    const int lacquerMat  = addTexturedMaterial(s, "pedestal: black lacquer", "flamed_black_veneer");
    const int velvetMat   = addTexturedMaterial(s, "pedestal: red velvet", "velour_velvet");
    const int brassMat    = addMaterial(s, "pedestal: brass trim", {0.91f, 0.74f, 0.42f}, 0.3f, 1.0f);
    const int rustMat     = addTexturedMaterial(s, "lamp: rusty metal", "rusty_metal_04");
    s.materials[rustMat].metallicTex = addTexture(s, "textures/rusty_metal_04/rusty_metal_04_metal_1k.jpg");
    const int bulbMat     = addMaterial(s, "lamp: bulb", glm::vec3(1.0f), 0.2f);
    s.materials[bulbMat].emission = glm::vec3(20.0f);  // bright white glow, seen from below
    const int bodyMat     = addMaterial(s, "placeholder body", {0.12f, 0.35f, 0.40f}, 0.4f);
    const int frontMat    = addMaterial(s, "placeholder front", {0.80f, 0.45f, 0.15f}, 0.3f, 1.0f);

    // Hallway shell: floor (-Y), four walls (+-Z, +-X) and ceiling (+Y) each get their own material.
    Mesh hall;
    hall.name = "hallway";
    const glm::vec3 hmin(-kHallHalfWidth, 0.0f, -kHallHalfLength), hmax(kHallHalfWidth, kHallHeight, kHallHalfLength);
    addBox(hall, hmin, hmax, true, floorMat, 1u << 5, kFloorTile);
    addBox(hall, hmin, hmax, true, wallMat, 0x0F, kWallTile);
    addBox(hall, hmin, hmax, true, ceilingMat, 1u << 4, kCeilingTile);
    s.instances.push_back({"hallway", addMesh(s, std::move(hall)), {}, false});

    // One shared pedestal mesh, origin at bottom centre: an Art Deco stepped octagon.
    // Black lacquer plinth -> brass band -> tapered lacquer shaft -> brass collar -> cap with a
    // red velvet top. The cap is kPedestalSize across the flats and its top is at kPedestalHeight.
    Mesh ped;
    ped.name = "pedestal";
    const float cap = kPedestalSize * 0.5f;  // apothem
    const float top = kPedestalHeight;
    addPrism(ped, 8, 0.00f,        0.08f,        cap + 0.03f, cap + 0.03f, lacquerMat, kVeneerTile, lacquerMat, kVeneerTile);
    addPrism(ped, 8, 0.08f,        0.11f,        cap - 0.04f, cap - 0.04f, brassMat,   1.0f,        brassMat,   1.0f);
    addPrism(ped, 8, 0.11f,        top - 0.12f,  cap - 0.07f, cap - 0.09f, lacquerMat, kVeneerTile, lacquerMat, kVeneerTile);
    addPrism(ped, 8, top - 0.12f,  top - 0.09f,  cap - 0.03f, cap - 0.03f, brassMat,   1.0f,        brassMat,   1.0f);
    addPrism(ped, 8, top - 0.09f,  top,          cap,         cap,         lacquerMat, kVeneerTile, velvetMat,  kVelvetTile);
    const int pedMesh = addMesh(s, std::move(ped));

    // One shared hanging-lamp mesh, origin at the ceiling mount, hanging down -Y:
    // ceiling canopy -> thin rod -> neck -> rusty cone shade with a rolled rim. The emissive
    // bulb sits up inside the shade, so from the side you only see metal and from below the glow.
    constexpr float kRustTile = 0.5f;
    Mesh lamp;
    lamp.name = "hanging lamp";
    const float bulbY = -kLampDrop;
    addPrism(lamp, 8,  -0.03f, 0.00f,  0.060f, 0.060f, rustMat, kRustTile, rustMat, kRustTile);  // canopy
    addPrism(lamp, 8,  -0.60f, -0.03f, 0.008f, 0.008f, rustMat, kRustTile, rustMat, kRustTile);  // rod
    addPrism(lamp, 12, -0.68f, -0.60f, 0.035f, 0.030f, rustMat, kRustTile, rustMat, kRustTile);  // neck
    addPrism(lamp, 16, -0.90f, -0.68f, 0.200f, 0.050f, rustMat, kRustTile, rustMat, kRustTile);  // shade
    addPrism(lamp, 16, -0.92f, -0.90f, 0.206f, 0.206f, rustMat, kRustTile, -1,      0.0f);       // rim (open mouth)
    addPrism(lamp, 16, bulbY,  -0.70f, 0.040f, 0.030f, bulbMat, 1.0f,      bulbMat, 1.0f);       // bulb
    addDiscDown(lamp, 16, bulbY, 0.040f, bulbMat);
    const int lampMesh = addMesh(s, std::move(lamp));
    for (const ExhibitSlot& slot : kExhibits) {
        Instance l{std::string("lamp: ") + slot.name, lampMesh, {}, false};
        l.transform.position = lampAnchor(slot);
        s.instances.push_back(l);
    }

    for (const ExhibitSlot& slot : kExhibits) {
        if (slot.onPedestal) {
            Instance p{std::string("pedestal: ") + slot.name, pedMesh, {}, false};
            p.transform.position = {slot.position.x, 0.0f, slot.position.z};
            s.instances.push_back(p);
        }
        const int model = loadObj(s, slot.objPath);
        if (model >= 0) {
            // Exported assets face -Z. Slot yaw is defined for a +Z-facing mesh.
            ExhibitSlot oriented = slot;
            oriented.yawDeg += 180.0f;
            s.instances.push_back({slot.name, model, fitToSlot(s.meshes[model].bounds, oriented), true});
            continue;
        }

        // Placeholder: box of the slot's size, orange +Z face = the object's front.
        Mesh box;
        box.name = std::string("placeholder: ") + slot.name;
        const glm::vec3 e = slot.size * 0.5f;
        addBox(box, {-e.x, 0.0f, -e.z}, {e.x, slot.size.y, e.z}, false, bodyMat, 0x3F & ~1u);
        addBox(box, {-e.x, 0.0f, -e.z}, {e.x, slot.size.y, e.z}, false, frontMat, 1u);
        const int boxMesh = addMesh(s, std::move(box));

        Instance ex{slot.name, boxMesh, {}, true};
        ex.transform.position = slot.position;
        ex.transform.rotation = glm::angleAxis(glm::radians(slot.yawDeg), glm::vec3(0, 1, 0));
        s.instances.push_back(ex);
    }

    Mesh stand;
    stand.name = "information stand";
    addBox(stand, {-0.13f, 0.0f, -0.10f}, {0.13f, 0.045f, 0.10f}, false, lacquerMat);
    addBox(stand, {-0.022f, 0.045f, -0.022f}, {0.022f, 0.85f, 0.022f}, false, brassMat);
    const size_t plateStart = stand.vertices.size();
    addBox(stand, {-0.16f, 0.80f, -0.025f}, {0.16f, 1.06f, 0.025f}, false, brassMat);
    // Use one full UV rectangle for the paper insert, with a different print per stand.
    addBox(stand, {-0.147f, 0.813f, 0.025f}, {0.147f, 1.047f, 0.027f}, false, brassMat, 1u);
    const auto tilt = glm::angleAxis(glm::radians(-42.0f), glm::vec3(1, 0, 0));
    const glm::vec3 pivot(0.0f, 0.87f, 0.0f);
    for (size_t i = plateStart; i < stand.vertices.size(); ++i) {
        auto& vertex = stand.vertices[i];
        vertex.position = pivot + tilt * (vertex.position - pivot);
        vertex.normal = tilt * vertex.normal;
    }
    for (size_t i = 0; i < kExhibits.size(); ++i) {
        const auto& slot = kExhibits[i];
        const float yaw = slot.onPedestal ? 0.45f * slot.yawDeg : 0.0f;
        const float inward = slot.position.x < 0.0f ? 0.55f : -0.55f;
        const glm::vec3 offset = slot.onPedestal ? glm::vec3(inward, 0.0f, 0.53f)
                                                : glm::vec3(0.75f, 0.0f, 0.48f);
        const std::string objectPath(slot.objPath);
        const auto fileStart = objectPath.find_last_of('/') + 1;
        const auto fileEnd = objectPath.find_last_of('.');
        const auto cardPath = "labels/" + objectPath.substr(fileStart, fileEnd - fileStart) + ".png";
        const int paper = addMaterial(s, "printed exhibit card", glm::vec3(1.0f), 0.92f);
        s.materials[paper].baseColorTex = addTexture(s, cardPath);
        Mesh printedStand = stand;
        printedStand.submeshes.back().material = paper;
        const int standMesh = addMesh(s, std::move(printedStand));
        Instance sign{std::string("information: ") + slot.name, standMesh, {}, false, static_cast<int>(i)};
        sign.transform.position = glm::vec3(slot.position.x, 0.0f, slot.position.z) + offset;
        sign.transform.rotation = glm::angleAxis(glm::radians(yaw), glm::vec3(0, 1, 0));
        s.instances.push_back(std::move(sign));
    }
    return s;
}

std::vector<SpotLight> galleryLamps(float intensity) {
    std::vector<SpotLight> lamps;
    for (const ExhibitSlot& slot : kExhibits) {
        SpotLight l;
        l.position = lampAnchor(slot) - glm::vec3(0.0f, kLampDrop + 0.01f, 0.0f);  // just under the bulb
        // Aim at the middle of the exhibit (pedestal top + half its height).
        l.target = slot.position + glm::vec3(0.0f, 0.5f * slot.size.y, 0.0f);
        l.color = {1.0f, 0.86f, 0.66f};  // warm tungsten
        l.intensity = intensity;
        l.innerDeg = 20.0f;
        l.outerDeg = 42.0f;
        l.radius = 0.04f;
        l.ambient = 0.03f;
        lamps.push_back(l);
    }
    return lamps;
}

Transform fitToSlot(const AABB& b, const ExhibitSlot& slot) {
    Transform t;
    const glm::vec3 ext = b.extent();
    const float modelMax = std::max({ext.x, ext.y, ext.z, 1e-6f});
    const float slotMax = std::max({slot.size.x, slot.size.y, slot.size.z});
    const float scale = slotMax / modelMax;
    t.scale = glm::vec3(scale);
    t.rotation = glm::angleAxis(glm::radians(slot.yawDeg), glm::vec3(0, 1, 0));
    // Move the model's bottom centre to the origin, then onto the slot.
    const glm::vec3 bottomCentre(b.center().x, b.min.y, b.center().z);
    t.position = slot.position - t.rotation * (bottomCentre * scale);
    return t;
}

}  // namespace rtm

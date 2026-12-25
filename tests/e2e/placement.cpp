// Every example's levels are placed as things really stand, judged by the engine's own bounds and rays.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_physics/sweep.h"

#include "base/math/aabb.h"
#include "cook/cook.h"
#include "core/frame/body_pose.h"
#include "ecs/component/landscape/water.h"
#include "ecs/component/physics/buoyancy.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"
#include "system/physics/query.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;
namespace fs      = std::filesystem;

namespace {

constexpr float TOLERANCE = 0.01f;                  ///< In meters: how far a body may stand above what holds it or reach into another, and how far apart two faces still count as one plane.
constexpr float DEPTH     = 1000.0f;                ///< How far a level may reach from its origin, and how far down a body's rays look.
constexpr float GRID[]    = {-0.75f, 0.0f, 0.75f};  ///< Where a body's rays cross a face of its box, as shares of its half sizes.

const glm::vec3 UP(0.0f, 1.0f, 0.0f);

struct Misplaced {
    EntityId    entity;
    std::string why;
};

bool isBody(const Scene& scene, EntityId entity) {
    const Collider* collider = scene.tryGet<Collider>(entity);
    return collider && collider->enabled && !collider->isTrigger && scene.has<Rigidbody>(entity);
}

bool hangs(const Scene& scene, EntityId body) {
    const EntityId parent = HierarchyOperations::parentOf(scene, body);
    bool held = false;
    HierarchyOperations::forSelfAndAncestors(scene, parent, [&](EntityId up) {
        held = isBody(scene, up);
        return !held;
    });
    return held;
}

bool isGround(const Scene& scene, EntityId body) {
    const std::vector<ColliderPart>& held = scene.get<Collider>(body).parts;
    return std::any_of(held.begin(), held.end(), [](const ColliderPart& part) {
        return part.shape == ColliderShape::Terrain;
    });
}

std::string nameOf(const Scene& scene, EntityId entity) {
    const Name* name = scene.tryGet<Name>(entity);
    return name && name->value[0] ? name->value : "entity " + std::to_string(entity.slot());
}

std::string meters(float length) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.3f m", length);
    return text;
}

std::string at(const glm::vec3& point) {
    char text[64];
    std::snprintf(text, sizeof(text), "(%.2f, %.2f, %.2f)", point.x, point.y, point.z);
    return text;
}

Physics::Pose poseOf(Scene& scene, EntityId body) {
    const BodyPose pose = worldPoseOf(scene, body, scene.get<Transform>(body));
    return {pose.position, glm::mat3_cast(pose.rotation)};
}

std::vector<glm::vec3> facePoints(const Physics::Pose& pose, const Physics::AABB& box, float side) {
    std::vector<glm::vec3> points;
    for (const float u : GRID) {
        for (const float v : GRID) {
            const glm::vec3 local = box.center() + box.halfExtent() * glm::vec3(u, side, v);
            points.push_back(pose.position + pose.basis * local);
        }
    }
    return points;
}

float lowestPoint(const Scene& scene, const ResourceManager& resources, EntityId body, float collided) {
    float lowest = collided;
    for (const EntityId part : HierarchyOperations::collectSubtree(scene, body)) {
        EntityId holder = part;
        while (holder != body && !isBody(scene, holder)) {
            holder = HierarchyOperations::parentOf(scene, holder);
        }
        const Mesh* drawn     = holder == body && !isHidden(scene, part) ? scene.tryGet<Mesh>(part) : nullptr;
        const MeshAsset* mesh = drawn ? resources.tryGet(drawn->mesh) : nullptr;
        if (!mesh || mesh->vertices.empty()) continue;
        const glm::mat4 world = HierarchyOperations::computeWorldMatrix(scene, part);
        lowest = std::min(lowest, Math::transform(world, mesh->bounds).min.y);
    }
    return lowest;
}

void markCarried(Scene& scene, const QueryParts& parts, EntityId body, std::set<uint32_t>& carried) {
    const Physics::AABB box = colliderLocalBounds(scene, body, scene.get<Collider>(body));
    for (const glm::vec3& point : facePoints(poseOf(scene, body), box, 1.0f)) {
        const glm::vec3 start = point - UP * TOLERANCE;
        const std::optional<RayHit> hit = parts.raycast(start, UP, 2.0f * TOLERANCE, body);
        if (hit) carried.insert(hit->entity.slot());
    }
}

bool meets(const Scene& scene, EntityId body, const Physics::Pose& pose, const Physics::Cast& ray) {
    const std::vector<ColliderPart>& parts = scene.get<Collider>(body).parts;
    return std::any_of(parts.begin(), parts.end(), [&](const ColliderPart& part) {
        Physics::Hit hit;
        return Physics::sweepPart(physicsPartOf(scene, body, part), pose, ray, hit);
    });
}

void judgeStanding(
    Scene& scene,
    const ResourceManager& resources,
    const QueryParts& parts,
    EntityId body,
    bool carried,
    std::vector<Misplaced>& found
) {
    const Physics::Pose pose = poseOf(scene, body);
    const Physics::AABB box   = colliderLocalBounds(scene, body, scene.get<Collider>(body));
    const Physics::AABB world = Physics::transform(pose.basis, pose.position, box);
    const float lowest = lowestPoint(scene, resources, body, world.min.y);

    std::optional<float> under;
    for (const glm::vec3& point : facePoints(pose, box, 1.0f)) {
        const glm::vec3 start = point - UP * TOLERANCE;
        const std::optional<RayHit> hit = parts.raycast(start, -UP, DEPTH, body);
        if (!hit) continue;
        // What a ray meets higher up, and not through the body, stands beside it or on it.
        const Physics::Cast down{start, -UP, 0.0f, hit->distance};
        if (hit->point.y > lowest + TOLERANCE && !meets(scene, body, pose, down)) continue;
        under = std::max(under.value_or(hit->point.y), hit->point.y);
    }
    if (!under) return;
    if (*under > lowest + TOLERANCE) {
        found.push_back({body, "sinks " + meters(*under - lowest) + " into what is under it"});
    } else if (*under < lowest - TOLERANCE && !carried) {
        found.push_back({body, "stands " + meters(lowest - *under) + " over what is under it"});
    }
}

void judgeReach(Scene& scene, const QueryParts& parts, EntityId body, std::vector<Misplaced>& found) {
    const Physics::Pose pose = poseOf(scene, body);
    std::set<uint32_t> reaching;
    for (const ColliderPart& part : scene.get<Collider>(body).parts) {
        glm::vec3 half;
        if (part.shape == ColliderShape::Box) {
            half = part.halfExtents;
        } else if (part.shape == ColliderShape::Capsule) {
            half = glm::vec3(part.radius, part.halfHeight + part.radius, part.radius);
        } else {
            // A mesh or a terrain has no inside to reach into. The rays of the other body find it.
            continue;
        }
        const glm::vec3 inner = glm::max(half - TOLERANCE, glm::vec3(0.0f));
        for (int axis = 0; axis < 3; ++axis) {
            if (inner[axis] <= 0.0f) continue;
            const int across = (axis + 1) % 3;
            const int up     = (axis + 2) % 3;
            for (const float u : GRID) {
                for (const float v : GRID) {
                    glm::vec3 local(0.0f);
                    local[axis]   = -inner[axis];
                    local[across] = u * inner[across];
                    local[up]     = v * inner[up];
                    const glm::vec3 start = pose.position + pose.basis * (part.center + local);
                    const float through = 2.0f * inner[axis];
                    const std::optional<RayHit> hit = parts.raycast(start, pose.basis[axis], through, body);
                    if (!hit || !reaching.insert(hit->entity.slot()).second) continue;
                    found.push_back({body, nameOf(scene, hit->entity) + " reaches in at " + at(hit->point)});
                }
            }
        }
    }
}

struct Face {
    EntityId  entity;
    glm::vec3 corners[3] = {};
    glm::vec3 normal     = {0.0f, 1.0f, 0.0f};
    float     offset     = 0.0f;  ///< The distance of its plane from the world's origin, along the normal.
};

std::vector<Face> drawnFaces(const Scene& scene, const ResourceManager& resources) {
    std::vector<Face> faces;
    scene.forEach<Mesh>([&](EntityId entity, const Mesh& drawn) {
        const MeshAsset* mesh = resources.tryGet(drawn.mesh);
        if (!mesh || !mesh->skin.empty() || scene.has<Water>(entity) || isHidden(scene, entity)) return;
        const glm::mat4 world = HierarchyOperations::computeWorldMatrix(scene, entity);
        for (size_t i = 0; i + 2 < mesh->indices.size(); i += 3) {
            Face face;
            face.entity = entity;
            for (int k = 0; k < 3; ++k) {
                const glm::vec3& local = mesh->vertices[mesh->indices[i + k]].position;
                face.corners[k] = glm::vec3(world * glm::vec4(local, 1.0f));
            }
            // Too narrow to cover another face by more than the tolerance.
            const glm::vec3& first = face.corners[0];
            const glm::vec3 across = glm::cross(face.corners[1] - first, face.corners[2] - first);
            if (glm::length(across) <= TOLERANCE * TOLERANCE) continue;
            face.normal = glm::normalize(across);
            face.offset = glm::dot(face.normal, face.corners[0]);
            faces.push_back(face);
        }
    });
    return faces;
}

int seenAlong(const glm::vec3& normal) {
    const glm::vec3 n = glm::abs(normal);
    return n.x >= n.y && n.x >= n.z ? 0 : (n.y >= n.z ? 1 : 2);
}

bool cover(const Face& a, const Face& b) {
    const int seen = seenAlong(a.normal);
    const auto flat = [&](const glm::vec3& p) { return glm::vec2(p[(seen + 1) % 3], p[(seen + 2) % 3]); };
    for (const Face* edged : {&a, &b}) {
        for (int k = 0; k < 3; ++k) {
            const glm::vec2 edge = flat(edged->corners[(k + 1) % 3]) - flat(edged->corners[k]);
            const glm::vec2 axis = glm::normalize(glm::vec2(-edge.y, edge.x));
            const auto span = [&](const Face& face) {
                const float first  = glm::dot(axis, flat(face.corners[0]));
                const float second = glm::dot(axis, flat(face.corners[1]));
                const float third  = glm::dot(axis, flat(face.corners[2]));
                return std::make_pair(std::min({first, second, third}), std::max({first, second, third}));
            };
            const auto [lowA, highA] = span(a);
            const auto [lowB, highB] = span(b);
            if (std::min(highA, highB) - std::max(lowA, lowB) <= TOLERANCE) return false;
        }
    }
    return true;
}

using Cell = std::tuple<int, int, int, int64_t>;

Cell cellOf(const Face& face) {
    const glm::ivec3 facing = glm::ivec3(glm::round(face.normal * 1000.0f));
    const int64_t band = static_cast<int64_t>(std::floor(face.offset / TOLERANCE));
    return {facing.x, facing.y, facing.z, band};
}

constexpr float   TILE       = 0.5f;  ///< In meters. Only faces in the same tile are compared.
constexpr int64_t MOST_TILES = 4096;  ///< The most tiles that a face is filed under. A larger face is compared with every face of its plane.

struct Tiles {
    int64_t low[2]  = {0, 0};
    int64_t high[2] = {0, 0};

    int64_t count() const { return (high[0] - low[0] + 1) * (high[1] - low[1] + 1); }
};

Tiles tilesOf(const Face& face, int seen) {
    Tiles tiles;
    for (int k = 0; k < 2; ++k) {
        const int axis    = (seen + 1 + k) % 3;
        const float least = std::min({face.corners[0][axis], face.corners[1][axis], face.corners[2][axis]});
        const float most  = std::max({face.corners[0][axis], face.corners[1][axis], face.corners[2][axis]});
        tiles.low[k]  = static_cast<int64_t>(std::floor(least / TILE));
        tiles.high[k] = static_cast<int64_t>(std::floor(most / TILE));
    }
    return tiles;
}

void judgeFaces(const Scene& scene, const ResourceManager& resources, std::vector<Misplaced>& found) {
    const std::vector<Face> faces = drawnFaces(scene, resources);
    std::map<Cell, std::vector<size_t>> cells;
    for (size_t i = 0; i < faces.size(); ++i) cells[cellOf(faces[i])].push_back(i);

    std::set<std::pair<uint32_t, uint32_t>> fighting;
    const auto judge = [&](const Face& a, const Face& b) {
        if (a.entity == b.entity || std::abs(a.offset - b.offset) > TOLERANCE) return;
        const std::pair<uint32_t, uint32_t> pair = std::minmax(a.entity.slot(), b.entity.slot());
        if (fighting.count(pair) || !cover(a, b)) return;
        fighting.insert(pair);
        const std::string over = nameOf(scene, b.entity) + "'s at " + at(a.corners[0]);
        found.push_back({a.entity, "draws a face in one plane over " + over});
    };
    for (const auto& [cell, inCell] : cells) {
        // A plane near the edge of its band can have its match in the next band.
        const auto [x, y, z, band] = cell;
        std::vector<size_t> near   = inCell;
        if (const auto twin = cells.find({x, y, z, band + 1}); twin != cells.end()) {
            near.insert(near.end(), twin->second.begin(), twin->second.end());
        }
        const int seen = seenAlong(
            glm::vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z))
        );
        std::map<std::pair<int64_t, int64_t>, std::vector<size_t>> tiled;
        std::vector<size_t> large;
        for (const size_t i : near) {
            const Tiles tiles = tilesOf(faces[i], seen);
            if (tiles.count() > MOST_TILES) {
                large.push_back(i);
                continue;
            }
            for (int64_t u = tiles.low[0]; u <= tiles.high[0]; ++u) {
                for (int64_t v = tiles.low[1]; v <= tiles.high[1]; ++v) tiled[{u, v}].push_back(i);
            }
        }
        for (const size_t i : inCell) {
            const Face& a     = faces[i];
            const Tiles tiles = tilesOf(a, seen);
            if (tiles.count() > MOST_TILES) {
                for (const size_t other : near) judge(a, faces[other]);
                continue;
            }
            for (int64_t u = tiles.low[0]; u <= tiles.high[0]; ++u) {
                for (int64_t v = tiles.low[1]; v <= tiles.high[1]; ++v) {
                    const auto tile = tiled.find({u, v});
                    if (tile == tiled.end()) continue;
                    for (const size_t other : tile->second) judge(a, faces[other]);
                }
            }
            for (const size_t other : large) judge(a, faces[other]);
        }
    }
}

std::vector<Misplaced> misplaced(Scene& scene, const ResourceManager& resources) {
    std::vector<EntityId> bodies;
    scene.forEach<Collider>([&](EntityId entity, const Collider&) {
        if (isBody(scene, entity)) bodies.push_back(entity);
    });
    QueryParts parts;
    parts.gather(scene, QueryFilter{}, Math::AABB{glm::vec3(-DEPTH), glm::vec3(DEPTH)});

    std::set<uint32_t> carried;
    for (const EntityId body : bodies) markCarried(scene, parts, body, carried);

    std::vector<Misplaced> found;
    for (const EntityId body : bodies) {
        // The physics places a float on the water, so it needs no body under it.
        if (!hangs(scene, body) && !scene.has<Buoyancy>(body) && !isGround(scene, body)) {
            judgeStanding(scene, resources, parts, body, carried.count(body.slot()) > 0, found);
        }
        judgeReach(scene, parts, body, found);
    }
    judgeFaces(scene, resources, found);
    return found;
}

struct Yard {
    Scene           scene;
    ResourceManager resources;
    MeshHandle      cube;
    EntityId        floor;

    Yard() {
        cube  = resources.add(engineShape(EngineShapes::CUBE), "test:cube");
        floor = box({0.0f, -0.5f, 0.0f}, {20.0f, 1.0f, 20.0f}, Physics::Motion::Static);
    }

    EntityId box(
        const glm::vec3& center,
        const glm::vec3& size,
        Physics::Motion motion = Physics::Motion::Dynamic
    ) {
        const EntityId id = scene.createEntity();
        Transform placed;
        placed.position = center;
        scene.add(id, placed);
        Collider collider;
        collider.parts[0].halfExtents = size * 0.5f;
        scene.add(id, collider);
        Rigidbody body;
        body.motion = motion;
        scene.add(id, body);

        const EntityId drawn = scene.createEntity();
        Transform scaled;
        scaled.scale = size;
        scene.add(drawn, scaled);
        Mesh mesh;
        mesh.mesh = cube;
        scene.add(drawn, mesh);
        HierarchyOperations::setParent(scene, drawn, id);
        return id;
    }

    std::vector<Misplaced> judged() {
        awaitColliders(scene, resources);
        return misplaced(scene, resources);
    }

    static bool names(const std::vector<Misplaced>& found, EntityId entity) {
        for (const Misplaced& one : found) {
            if (one.entity == entity) return true;
        }
        return false;
    }
};

} // namespace

TEST("a body standing off what is under it, or sunk into it, is named, and one resting on it, on posts thinner than its rays are apart, round higher ground, or hanging is not") {
    Yard yard;
    const EntityId resting  = yard.box({0.0f, 0.5f, 0.0f}, glm::vec3(1.0f));
    const EntityId stacked  = yard.box({0.0f, 1.25f, 0.0f}, glm::vec3(0.5f));
    const EntityId floating = yard.box({3.0f, 0.55f, 0.0f}, glm::vec3(1.0f));
    const EntityId sunk     = yard.box({6.0f, 0.4f, 0.0f}, glm::vec3(1.0f));

    // A deck on two thin posts, and a lantern under its edge that is placed relative to it.
    const glm::vec3 post(0.1f, 2.0f, 0.1f);
    const EntityId  left    = yard.box({-5.0f, 1.0f, -1.9f}, post, Physics::Motion::Static);
    const EntityId  right   = yard.box({-5.0f, 1.0f, 1.9f}, post, Physics::Motion::Static);
    const EntityId  deck    = yard.box({-5.0f, 2.05f, 0.0f}, {1.0f, 0.1f, 4.0f}, Physics::Motion::Static);
    const EntityId  lantern = yard.box({-0.6f, -0.55f, 0.0f}, glm::vec3(0.2f));
    HierarchyOperations::setParent(yard.scene, lantern, deck);

    // A terrace, and a wall round two of its sides that is a little higher.
    const EntityId terrace = yard.box({7.0f, 0.5f, 5.0f}, {2.0f, 1.0f, 2.0f}, Physics::Motion::Static);
    const EntityId wall    = yard.box({5.75f, 0.55f, 5.0f}, {0.5f, 1.1f, 2.0f}, Physics::Motion::Static);
    ColliderPart other;
    other.center      = {1.0f, 0.0f, 1.25f};
    other.halfExtents = {1.25f, 0.55f, 0.25f};
    yard.scene.get<Collider>(wall).parts.push_back(other);

    const std::vector<Misplaced> found = yard.judged();
    CHECK(Yard::names(found, floating));
    CHECK(Yard::names(found, sunk));
    for (const EntityId placed : {yard.floor, resting, stacked, left, right, deck, lantern, terrace, wall}) {
        CHECK(!Yard::names(found, placed));
    }
}

TEST("a body reaching into another past a centimeter is named, and one touching it is not") {
    Yard yard;
    const EntityId wall     = yard.box({0.0f, 1.5f, 0.0f}, {0.5f, 3.0f, 6.0f}, Physics::Motion::Static);
    const EntityId touching = yard.box({0.75f, 0.5f, -2.0f}, glm::vec3(1.0f));
    const EntityId reaching = yard.box({0.7f, 0.5f, 2.0f}, glm::vec3(1.0f));

    const std::vector<Misplaced> found = yard.judged();
    CHECK(Yard::names(found, reaching));
    CHECK(Yard::names(found, wall));
    CHECK(!Yard::names(found, touching));
}

TEST("two meshes drawing faces in one plane over each other are named, and faces back to back are not, nor one built hidden") {
    Yard yard;
    const EntityId resting = yard.box({0.0f, 0.5f, 0.0f}, glm::vec3(1.0f));
    // A slab whose top is level with the floor's, so the two flicker.
    const EntityId slab = yard.box({5.0f, -0.5f, 5.0f}, {4.0f, 1.0f, 4.0f}, Physics::Motion::Static);
    // Another such slab, which draws nothing until a game shows it.
    const EntityId hidden = yard.box({-5.0f, -0.5f, -5.0f}, {4.0f, 1.0f, 4.0f}, Physics::Motion::Static);
    yard.scene.add(hidden, Hidden{});

    const std::vector<Misplaced> found = yard.judged();
    const auto drawnBy = [&](EntityId body) {
        return std::any_of(found.begin(), found.end(), [&](const Misplaced& one) {
            return HierarchyOperations::parentOf(yard.scene, one.entity) == body
                && one.why.find("one plane") != std::string::npos;
        });
    };
    const bool fighting = drawnBy(slab) || drawnBy(yard.floor);
    CHECK(fighting);
    CHECK(!drawnBy(resting));
    const auto pairs = std::count_if(found.begin(), found.end(), [](const Misplaced& one) {
        return one.why.find("one plane") != std::string::npos;
    });
    CHECK(pairs == 1);
}

TEST("every example's level stands as built: each body rests on what is under it, none reaches into another, and no two faces fight") {
    int levels = 0;
    std::vector<std::string> faults;
    for (const fs::path& root : projectsIn(Roots::examples())) {
        // As the editor does, so each asset that a level names is cooked as it loads.
        openTreeProject(root);
        setCooker(&Cook::cookAsset);
        AssetFolder::engine().open();
        AssetFolder::project().open();
        std::vector<fs::path> files;
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(root / Roots::Folder::scenes, ec)) {
            if (entry.path().extension() == ".json") files.push_back(entry.path());
        }
        std::sort(files.begin(), files.end());
        for (const fs::path& file : files) {
            ++levels;
            Scene scene;
            ResourceManager resources;
            REQUIRE(SceneSerializer::load(scene, resources, file.string()));
            CHECK(awaitAsyncLoads(resources));
            awaitColliders(scene, resources);
            const std::string level = file.lexically_relative(Roots::examples()).generic_string();
            for (const Misplaced& one : misplaced(scene, resources)) {
                const glm::mat4 world  = HierarchyOperations::computeWorldMatrix(scene, one.entity);
                const std::string what = nameOf(scene, one.entity) + " at " + at(world[3]);
                faults.push_back(level + ": " + what + " " + one.why);
            }
        }
    }
    for (const std::string& fault : faults) std::printf("  %s\n", fault.c_str());
    std::printf("%d levels\n", levels);
    CHECK(levels > 0);
    CHECK(faults.empty());
}

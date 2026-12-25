// Parents and children.

#include <algorithm>
#include <limits>
#include <string>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

#include "vkm_log/assert.h"

#include "core/frame/hidden_set.h"
#include "core/host_chrome.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/entity_copy.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/scene/scene_serializer.h"
#include "resource/resource_manager.h"
#include "system/hierarchy/hierarchy_system.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/scratch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Ops = Vkm::Engine::HierarchyOperations;

namespace {

EntityId posed(
    Scene& scene,
    const glm::vec3& position,
    const glm::quat& rotation = glm::quat(1, 0, 0, 0),
    const glm::vec3& scale = glm::vec3(1.0f)
) {
    const EntityId id = scene.createEntity();
    Transform t;
    t.position = position;
    t.rotation = rotation;
    t.scale    = scale;
    scene.add(id, t);
    return id;
}

glm::mat4 local(const Scene& scene, EntityId id) {
    return Transform::computeModelMatrix(scene.get<Transform>(id));
}

glm::mat4 world(const Scene& scene, EntityId id) { return scene.get<WorldTransform>(id).model; }

float apart(const glm::mat4& a, const glm::mat4& b) {
    float most = 0.0f;
    for (int c = 0; c < 4; ++c) most = std::max(most, glm::length(a[c] - b[c]));
    return most;
}

std::vector<EntityId> childrenOf(const Scene& scene, EntityId parent) {
    std::vector<EntityId> out;
    Ops::forEachChild(scene, parent, [&](EntityId child) { out.push_back(child); });
    return out;
}

} // namespace

TEST("a child stands at its parent's pose times its own, down a chain, as the frame resolves it") {
    Game game;
    Scene& scene = game.scene();
    const EntityId root = posed(scene, {5, 0, 0}, glm::angleAxis(0.7f, glm::vec3(0, 1, 0)), glm::vec3(2.0f));
    const EntityId mid  = posed(scene, {0, 1, 0}, glm::angleAxis(-0.4f, glm::vec3(1, 0, 0)));
    const EntityId leaf = posed(scene, {0, 0, -3}, glm::quat(1, 0, 0, 0), glm::vec3(0.5f, 1.0f, 3.0f));
    Ops::setParent(scene, mid, root);
    Ops::setParent(scene, leaf, mid);

    game.run(1);

    const glm::mat4 expected = local(scene, root) * local(scene, mid) * local(scene, leaf);
    CHECK(apart(world(scene, leaf), expected) < 1e-4f);
    CHECK(apart(world(scene, mid), local(scene, root) * local(scene, mid)) < 1e-4f);
    CHECK(apart(Ops::computeWorldMatrix(scene, leaf), expected) < 1e-4f);
    CHECK(Ops::spaceOf(scene, leaf).toWorld == Ops::computeWorldMatrix(scene, leaf));
    CHECK_NEAR(resolvedWorldPosition(scene, leaf, scene.get<Transform>(leaf)), glm::vec3(expected[3]), 1e-4f);
}

TEST("an entity without a Transform starts its chain again, in the frame as in computeWorldMatrix") {
    Game game;
    Scene& scene = game.scene();
    const EntityId root = posed(scene, {5, 0, 0});
    const EntityId mid  = posed(scene, {0, 2, 0}, glm::angleAxis(0.6f, glm::vec3(0, 0, 1)));
    const EntityId leaf = posed(scene, {1, 0, 0});
    Ops::setParent(scene, mid, root);
    Ops::setParent(scene, leaf, mid);

    // Removed after a frame has resolved it. The child then stands by its own Transform alone.
    game.run(3, [&](int frame) {
        if (frame == 1) scene.remove<Transform>(mid);
    });
    CHECK(apart(world(scene, mid), glm::mat4(1.0f)) < 1e-6f);
    CHECK(apart(world(scene, leaf), local(scene, leaf)) < 1e-6f);
    CHECK(apart(Ops::computeWorldMatrix(scene, leaf), world(scene, leaf)) < 1e-6f);
}

TEST("a thing placed under a parent scaled to zero stands where it was asked to once the parent has its size again") {
    const glm::quat turn = glm::angleAxis(0.8f, glm::normalize(glm::vec3(1, 2, 3)));
    Transform asked;
    asked.position = {3, 4, 5};
    asked.rotation = glm::angleAxis(0.5f, glm::vec3(0, 1, 0));
    asked.scale    = {1, 2, 3};
    const glm::mat4 wanted = Transform::computeModelMatrix(asked);
    for (const glm::vec3& flat : {glm::vec3(1, 0, 1), glm::vec3(-1, 0, 1), glm::vec3(0, 0, 1), glm::vec3(0)}) {
        Scene scene;
        const EntityId top = posed(scene, {5, 1, 0}, turn, flat);
        const EntityId mid = posed(scene, {0, 2, 0}, glm::angleAxis(1.1f, glm::vec3(1, 0, 0)));
        Ops::setParent(scene, mid, top);
        std::vector<EntityId> placed;
        for (const EntityId parent : {top, mid}) {
            CHECK(Ops::isFlattened(scene, parent));
            placed.push_back(scene.createEntity());
            scene.add(placed.back(), Ops::localTransformUnder(scene, parent, asked));
            Ops::setParent(scene, placed.back(), parent);
        }

        scene.get<Transform>(top).scale = glm::vec3(flat.x < 0.0f ? -1 : 1, 1, 1);
        for (const EntityId id : placed) {
            CHECK(!Ops::isFlattened(scene, id));
            CHECK(apart(Ops::computeWorldMatrix(scene, id), wanted) < 1e-4f);
        }
    }
}

TEST("a thing taken to another parent keeps its place, its turn and its size, scaled to zero too, and under its own parent every bit") {
    Scene scene;
    const EntityId large = posed(scene, {5, 1, 0}, glm::angleAxis(0.8f, glm::normalize(glm::vec3(1, 2, 3))), glm::vec3(2));
    const EntityId small = posed(scene, {0, 2, 0}, glm::angleAxis(1.1f, glm::vec3(1, 0, 0)), glm::vec3(0.5f));
    Transform own;
    own.position = {3, 4, 5};
    own.rotation = glm::angleAxis(0.5f, glm::vec3(0, 1, 0));
    const glm::mat4 stands = Ops::computeWorldMatrix(scene, large) * Transform::computeModelMatrix(own);
    for (const glm::vec3& scale : {glm::vec3(1, -2, 3), glm::vec3(1, 0, 2), glm::vec3(0, 0, 1), glm::vec3(0)}) {
        own.scale = scale;
        Transform moved = Ops::localTransformUnder(scene, small, own, large);
        CHECK_NEAR(moved.scale, 4.0f * scale, 1e-4f);
        // Its matrix shows the turn once it has a size.
        moved.scale = glm::vec3(4);
        CHECK(apart(Ops::computeWorldMatrix(scene, small) * Transform::computeModelMatrix(moved), stands) < 1e-4f);

        const Transform stayed = Ops::localTransformUnder(scene, large, own, large);
        CHECK(Transform::computeModelMatrix(stayed) == Transform::computeModelMatrix(own));
    }
}

TEST("what is brought into an entity's space and out again is where it was, scaled to zero or not, and null is the world") {
    const glm::quat turn = glm::angleAxis(0.8f, glm::normalize(glm::vec3(1, 2, 3)));
    const glm::vec4 point(3, 4, 5, 1);
    for (const glm::vec3& scale : {glm::vec3(2, -1, 0.5f), glm::vec3(1, 0, 1), glm::vec3(0)}) {
        Scene scene;
        const EntityId top  = posed(scene, {5, 1, 0}, turn, scale);
        const EntityId leaf = posed(scene, {0, 2, 0}, glm::angleAxis(1.1f, glm::vec3(1, 0, 0)));
        Ops::setParent(scene, leaf, top);
        const Ops::Space space = Ops::spaceOf(scene, leaf);
        CHECK_NEAR(glm::vec3(space.toWorld * (space.fromWorld * point)), glm::vec3(point), 1e-4f);
    }
    const Ops::Space world = Ops::spaceOf(Scene{}, EntityId{});
    CHECK(world.toWorld == glm::mat4(1.0f));
    CHECK(world.fromWorld == glm::mat4(1.0f));
}

TEST("under a model kept very small a thing is placed where it was asked to, and a body where it stands once the model has a size") {
    Transform asked;
    asked.position = {3, 4, 5};
    asked.rotation = glm::angleAxis(0.5f, glm::vec3(0, 1, 0));
    const glm::quat turn = glm::angleAxis(0.8f, glm::normalize(glm::vec3(1, 2, 3)));
    // A model in microns, and one just above the scale below which bodies wait.
    for (const float small : {1e-6f, 1e-3f}) {
        Scene scene;
        const EntityId model = posed(scene, {5, 1, 0}, turn, glm::vec3(small));
        const EntityId child = scene.createEntity();
        scene.add(child, Ops::localTransformUnder(scene, model, asked));
        Ops::setParent(scene, child, model);
        CHECK(apart(Ops::computeWorldMatrix(scene, child), Transform::computeModelMatrix(asked)) < 1e-4f);

        const glm::mat4 stands = Ops::computeWorldMatrix(scene, model);
        const glm::mat4 sized  = Transform::computeModelMatrix({{5, 1, 0}, turn});
        CHECK(Ops::spaceOf(scene, model).toWorld == stands);
        CHECK(Ops::isFlattened(scene, model) == (small < 1e-4f));
        CHECK(Ops::bodySpaceOf(scene, model).toWorld == (small < 1e-4f ? sized : stands));
    }
}

TEST("the way into an entity's space is of finite numbers at any scale, its own or multiplied down its parents") {
    const glm::quat turn = glm::angleAxis(0.8f, glm::normalize(glm::vec3(1, 2, 3)));
    const glm::vec4 endless(std::numeric_limits<float>::infinity());
    const auto isFinite = [&](const glm::mat4& matrix) {
        bool all = true;
        for (int column = 0; column < 4; ++column) all &= glm::all(glm::lessThan(glm::abs(matrix[column]), endless));
        return all;
    };
    int broken = 0;
    for (const float above : {1.0f, 0.01f}) {
        // Down to the least that a float holds.
        for (float scale = 1.0f; scale > 0.0f; scale *= 0.5f) {
            Scene scene;
            const EntityId top  = posed(scene, {5, 1, 0}, turn, glm::vec3(above));
            const EntityId leaf = posed(scene, {0, 2, 0}, turn, glm::vec3(scale));
            Ops::setParent(scene, leaf, top);
            broken += !isFinite(Ops::spaceOf(scene, leaf).fromWorld);
            // The physics puts a body back by the matrix itself.
            broken += !Ops::isFlattened(scene, leaf) && !isFinite(glm::inverse(Ops::computeWorldMatrix(scene, leaf)));
        }
    }
    CHECK(broken == 0);
}

TEST("a moved parent moves its children in the frame it moved") {
    Game game;
    Scene& scene = game.scene();
    const EntityId root  = posed(scene, {0, 0, 0});
    const EntityId child = posed(scene, {1, 0, 0});
    const EntityId grand = posed(scene, {0, 2, 0});
    Ops::setParent(scene, child, root);
    Ops::setParent(scene, grand, child);

    int wrong = 0;
    game.run(6, [&](int frame) {
        wrong += glm::length(
            glm::vec3(world(scene, grand)[3]) - (scene.get<Transform>(root).position + glm::vec3(1, 2, 0))
        ) > 1e-5f;
        scene.get<Transform>(root).position = glm::vec3(frame * 3.0f, 0.0f, -frame * 1.0f);
    });
    CHECK(wrong == 0);
}

TEST("a reparent keeps sibling order, and one that would make a ring is refused") {
    Scene scene;
    const EntityId parent = posed(scene, {0, 0, 0});
    const EntityId a      = posed(scene, {}), b = posed(scene, {}), c = posed(scene, {});
    Ops::setParent(scene, a, parent);
    Ops::setParent(scene, c, parent);
    Ops::setParent(scene, b, parent, c);
    CHECK(childrenOf(scene, parent) == std::vector<EntityId>{a, b, c});

    // A ring is refused, and nothing moves.
    Ops::setParent(scene, parent, b);
    CHECK(countInLog("cycle") == 1);
    CHECK(!scene.get<Hierarchy>(parent).parent());
    CHECK(childrenOf(scene, parent) == std::vector<EntityId>{a, b, c});

    Ops::removeFromParent(scene, b);
    CHECK(childrenOf(scene, parent) == std::vector<EntityId>{a, c});
    CHECK(!scene.has<Hierarchy>(b));

    // It still has a child, so it keeps its Hierarchy, now as a root.
    const EntityId under = posed(scene, {});
    Ops::setParent(scene, under, a);
    Ops::removeFromParent(scene, a);
    CHECK(!Ops::parentOf(scene, a));
    CHECK(childrenOf(scene, a) == std::vector<EntityId>{under});
    CHECK(childrenOf(scene, parent) == std::vector<EntityId>{c});
}

TEST("a chain of ten thousand is built, resolved, refused a ring, saved, loaded, copied and destroyed, as walks do it") {
    constexpr size_t LINKS = 10000;
    Game game;
    Scene& scene = game.scene();
    ResourceManager none;
    const size_t others = scene.entityCount();
    std::vector<EntityId> chain{posed(scene, {5.0f, 0.0f, 0.0f})};
    for (size_t i = 1; i < LINKS; ++i) {
        const EntityId link = posed(scene, {0.0f, 1.0f, 0.0f});
        Ops::setParent(scene, link, chain.back());
        chain.push_back(link);
    }
    CHECK(Ops::isAncestorOf(scene, chain.front(), chain.back()));

    game.run(1);
    const glm::mat4 leaf = world(scene, chain.back());
    CHECK(glm::vec3(leaf[3]) == glm::vec3(5.0f, static_cast<float>(LINKS - 1), 0.0f));
    CHECK(Ops::computeWorldMatrix(scene, chain.back()) == leaf);

    Ops::setParent(scene, chain.front(), chain.back());
    CHECK(countInLog("cycle") == 1);

    const std::string saved = SceneSerializer::saveToString(scene, none);
    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded, none));
    CHECK(SceneSerializer::saveToString(loaded, none) == saved);

    // A copy takes the components, and its links are made again.
    const std::vector<EntityId> whole = Ops::collectSubtree(scene, chain.front());
    REQUIRE(whole == chain);
    std::vector<EntityId> copies;
    for (size_t i = 0; i < LINKS; ++i) copies.push_back(scene.createEntity());
    scene.addCopy(scene.copyEntities(whole), copies);
    for (size_t i = 1; i < LINKS; ++i) Ops::setParent(scene, copies[i], copies[i - 1]);
    CHECK(Ops::collectSubtree(scene, copies.front()) == copies);

    scene.destroyEntity(chain.front());
    CHECK(scene.entityCount() == others + LINKS);
    CHECK(Ops::computeWorldMatrix(scene, copies.back()) == leaf);
}

TEST("an entity with no parent and no children left is outside the hierarchy again, whichever end it was") {
    Scene scene;
    ResourceManager none;
    const EntityId parent   = posed(scene, {1, 0, 0});
    const EntityId child    = posed(scene, {2, 0, 0});
    const EntityId other    = posed(scene, {3, 0, 0});
    const std::string alone = SceneSerializer::saveToString(scene, none);
    const auto linked = [&](EntityId id) {
        return scene.has<Hierarchy>(id) || scene.has<WorldTransform>(id);
    };

    // The parent loses its only child in three ways: the child is detached, moved or destroyed.
    Ops::setParent(scene, child, parent);
    CHECK(linked(parent));
    Ops::removeFromParent(scene, child);
    CHECK(!linked(child));
    CHECK(!linked(parent));
    CHECK(SceneSerializer::saveToString(scene, none) == alone);

    Ops::setParent(scene, child, parent);
    Ops::setParent(scene, child, other);
    CHECK(!linked(parent));
    CHECK(Ops::parentOf(scene, child) == other);
    Ops::setParent(scene, child, other);
    CHECK(childrenOf(scene, other) == std::vector<EntityId>{child});

    // An entity without children stays when it has a parent.
    Ops::setParent(scene, other, parent);
    scene.destroyEntity(child);
    CHECK(linked(other));
    CHECK(linked(parent));
    scene.destroyEntity(other);
    CHECK(!linked(parent));
}

TEST("a dead entity at either end of a reparent links nothing: it stops at an assert, or is refused where asserts are out") {
    const auto reparent = [](bool deadChild) {
        Scene scene;
        const EntityId one   = scene.createEntity();
        const EntityId other = scene.createEntity();
        scene.destroyEntity(deadChild ? one : other);
        Ops::setParent(scene, one, other);
        CHECK(!scene.has<Hierarchy>(deadChild ? other : one));
    };
    if (!Vkm::Log::ASSERTS) {
        reparent(true);
        reparent(false);
        CHECK(countInLog("an entity is dead") == 2);
    } else {
        CHECK(inChild([&] { reparent(true); }) == Ended::Stopped);
        CHECK(inChild([&] { reparent(false); }) == Ended::Stopped);
    }
}

TEST("a search finds the part nearest to its root, the root itself first, and of two as near the one under the earlier child") {
    Scene scene;
    const EntityId root = scene.createEntity();
    const auto childOf = [&](EntityId parent) {
        const EntityId id = scene.createEntity();
        Ops::setParent(scene, id, parent);
        return id;
    };
    const auto gemIn = [&](EntityId parent) {
        const EntityId id = childOf(parent);
        scene.add(id, makeName("Gem"));
        return id;
    };
    const auto gem = [&] { return Ops::findNamed(scene, root, "Gem"); };
    const EntityId first  = childOf(root);
    const EntityId second = childOf(root);

    // A walk down one branch after the other would meet this one first.
    gemIn(childOf(first));
    const EntityId nearer = gemIn(second);
    CHECK(gem() == nearer);
    // Only the gems have a Name.
    CHECK(Ops::findInSelfOrDescendants<Name>(scene, root) == nearer);
    CHECK(!Ops::findNamed(scene, root, "Crown"));

    const EntityId earlier = gemIn(first);
    CHECK(gem() == earlier);
    scene.add(root, makeName("Gem"));
    CHECK(gem() == root);

    scene.destroyEntity(root);
    CHECK(!gem());
    CHECK(!Ops::findNamed(scene, EntityId{}, "Gem"));
}

TEST("destroying an entity destroys its whole subtree and nothing else, and its parent keeps its other children") {
    Scene scene;
    const EntityId keep   = posed(scene, {});
    const EntityId root   = posed(scene, {});
    const EntityId left   = posed(scene, {}), right = posed(scene, {});
    const EntityId deep   = posed(scene, {});
    const EntityId beside = posed(scene, {});
    Ops::setParent(scene, root, keep);
    Ops::setParent(scene, left, root);
    Ops::setParent(scene, right, root);
    Ops::setParent(scene, deep, right);
    Ops::setParent(scene, beside, keep);

    CHECK(Ops::collectSubtree(scene, root) == std::vector<EntityId>{root, left, right, deep});
    scene.destroyEntity(root);

    for (const EntityId id : {root, left, right, deep}) CHECK(!scene.isAlive(id));
    CHECK(scene.isAlive(keep));
    CHECK(scene.isAlive(beside));
    CHECK(childrenOf(scene, keep) == std::vector<EntityId>{beside});
    CHECK(scene.entityCount() == 2u);
}

TEST("an observer hears of each entity a destroy takes, children before their parent, each still whole") {
    struct Heard : ISceneObserver {
        Scene*                scene = nullptr;
        std::vector<EntityId> order;
        size_t                whole = 0;

        void onEntityDestroyed(EntityId id) override {
            order.push_back(id);
            if (scene->isAlive(id) && scene->has<Transform>(id)) ++whole;
        }
    };
    Scene scene;
    const EntityId top  = posed(scene, {});
    const EntityId mid  = posed(scene, {});
    const EntityId leaf = posed(scene, {});
    const EntityId side = posed(scene, {});
    Ops::setParent(scene, mid, top);
    Ops::setParent(scene, side, top);
    Ops::setParent(scene, leaf, mid);
    Heard heard;
    heard.scene = &scene;
    scene.addObserver(&heard);

    scene.destroyEntity(top);
    scene.removeObserver(&heard);

    // The deepest entity first, and the root last.
    CHECK(heard.order == (std::vector<EntityId>{leaf, side, mid, top}));
    CHECK(heard.whole == 4u);
    CHECK(scene.entityCount() == 0u);
}

TEST("the frame hides a Hidden entity with its whole subtree, and the eye's roots only while its host authors") {
    World frame;
    Scene& scene = frame.scene;
    const EntityId top  = posed(scene, {});
    const EntityId mid  = posed(scene, {});
    const EntityId leaf = posed(scene, {});
    const EntityId side = posed(scene, {});
    Ops::setParent(scene, mid, top);
    Ops::setParent(scene, side, top);
    Ops::setParent(scene, leaf, mid);
    scene.add(mid, Hidden{});
    HierarchySystem hierarchy;
    const auto hidden = [&] {
        hierarchy.update(frame);
        return frame.hidden;
    };

    const HiddenSet* set = hidden();
    REQUIRE(set);
    CHECK(set->contains(mid));
    CHECK(set->contains(leaf));
    CHECK(!set->contains(top));
    CHECK(!set->contains(side));

    // It hides only while an author is looking.
    frame.chrome.hiddenInView = {side};
    CHECK(!hidden()->contains(side));
    frame.chrome.authoring = true;
    CHECK(hidden()->contains(side));

    // A new entity in the slot of a hidden one is not hidden.
    frame.chrome.hiddenInView.clear();
    scene.remove<Hidden>(mid);
    CHECK(hidden()->empty());
    scene.add(leaf, Hidden{});
    REQUIRE(hidden()->contains(leaf));
    scene.destroyEntity(leaf);
    const EntityId after = scene.createEntityAt(leaf.slot());
    REQUIRE(after.slot() == leaf.slot());
    CHECK(!frame.hidden->contains(after));
    CHECK(!isHidden(nullptr, top));
}

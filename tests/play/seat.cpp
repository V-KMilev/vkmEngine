#include "play/seat.h"

#include <variant>

#include "vkm_platform/input/input_state.h"

#include "base/math/rotation.h"
#include "core/input_map.h"
#include "core/player_settings.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "host.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/check.h"
#include "harness/example.h"

using namespace Vkm::Engine;

namespace Vkm::Test {

void giveUp(const std::string& why) {
    fail(__FILE__, __LINE__, why);
    throw Stop{};
}

Seat::Seat(const Project& project) : m_game(project.tickRate) {
    Engine::Engine& engine = m_game.engine();
    engine.open(project);
    engine.player().persistIn(Roots::playerFile(project.playerFolderOrName(), "settings.json"));
    engine.input().persistBindingsIn(Roots::playerFile(project.playerFolderOrName(), "controls.json"));
    giveScreen(m_game, project);
    REQUIRE(App::bootPlayedWorld(engine));
    REQUIRE(awaitAsyncLoads(m_game.resources()));
}

Seat::~Seat() = default;

EntityId Seat::find(std::string_view path) {
    EntityId at;
    while (!path.empty()) {
        const size_t cut = path.find('/');
        const std::string_view name = path.substr(0, cut);
        path = cut == std::string_view::npos ? std::string_view() : path.substr(cut + 1);
        at   = at ? HierarchyOperations::findNamed(scene(), at, name) : findNamed(scene(), name);
        if (!at) return {};
    }
    return at;
}

bool Seat::shows(std::string_view path) {
    const EntityId at = find(path);
    return at && !isHidden(scene(), at);
}

std::string Seat::words(std::string_view path) {
    const UIText* text = shows(path) ? scene().tryGet<UIText>(find(path)) : nullptr;
    return text ? text->text : std::string();
}

void Seat::pointAt(std::string_view path) {
    const UIElement* part = shows(path) ? scene().tryGet<UIElement>(find(path)) : nullptr;
    if (!part || part->screenRect.size.x <= 0.0f) giveUp("'" + std::string(path) + "' is not on the screen");
    const glm::vec2 middle = part->screenRect.pos + 0.5f * part->screenRect.size;
    m_game.engine().device().moveTo(middle.x, middle.y);
}

void Seat::hold(InputControl control, bool down) {
    Platform::InputState& device = m_game.engine().device();
    if (const auto* key = std::get_if<Platform::Key>(&control)) device.setKey(*key, down);
    else device.setButton(std::get<Platform::MouseButton>(control), down);
}

void Seat::look(const glm::vec3& way) {
    float yaw   = 0.0f;
    float pitch = 0.0f;
    Math::toYawPitch(glm::normalize(way), yaw, pitch);
    scene().forEach<FollowCamera, Transform>([&](EntityId, const FollowCamera&, Transform& lens) {
        lens.rotation = Math::fromYawPitch(yaw, pitch);
    });
}

glm::vec3 Seat::eye() {
    glm::vec3 at(0.0f);
    scene().forEach<FollowCamera, Transform>([&](EntityId, const FollowCamera&, const Transform& lens) { at = lens.position; });
    return at;
}

} // namespace Vkm::Test

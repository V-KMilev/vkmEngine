#define VKM_LOG_CATEGORY "AGENT"

#include "agent/picture_tools.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <future>
#include <memory>
#include <random>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <stb_image_resize2.h>

// A private copy, so that its settings do not affect other code.
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include "vkm_log/logger.h"
#include "vkm_platform/threading/thread_pool.h"

#include "agent/agent_components.h"
#include "agent/scene_tools.h"
#include "base/math/aabb.h"
#include "base/math/rotation.h"
#include "core/clock.h"
#include "core/frame/arrival/asset_loads.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame_context.h"
#include "core/frame_work.h"
#include "core/graphics.h"
#include "decoded_image.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "editor_core_context.h"
#include "editor_settings.h"
#include "editor_state.h"
#include "session/play_session.h"
#include "view/camera_controller_system.h"
#include "view/editor_viewpoint.h"
#include "view/view_framing.h"
#include "view/view_placement.h"

namespace Vkm::Engine::PictureTools {

namespace {

using Time = std::chrono::steady_clock::time_point;

constexpr std::chrono::seconds LONGEST_LOAD{5};     ///< For the light, and again for what another place needs. A world may never be done with them.
constexpr std::chrono::seconds LONGEST_PICTURE{10}; ///< From the frame that is asked for to its file.

constexpr uint32_t LONGEST_SIDE = 1024;  ///< In pixels. An agent sees no more in a larger one, and pays for it.
constexpr int      QUALITY      = 85;    ///< Of the JPEG, from 1 to 100.

constexpr float SMALLEST_RADIUS = 0.5f;                 ///< In meters. What has no size, such as a light, is shown with what is around it.
constexpr float LOOKED_DOWN     = glm::radians(-20.0f); ///< At least, so that the ground does not hide behind what stands on it.
constexpr float BEFORE_A_WALL   = 0.9f;                 ///< Of the way to it.

// The editor's view at another place, for as long as this lives.
class Detour {
    public:
        Detour(EditorCoreContext& ec, const EditorViewpoint& there)
            : m_document(ec.state.document)
            , m_camera(ec.cameraController)
            , m_play(ec.play)
            , m_path(m_document.path)
            , m_through(m_camera.lookingThrough())
            , m_viewpoint(m_camera.viewpoint())
            , m_ejected(m_play.isEjected())
        {
            m_play.setEjected(true);
            m_camera.lookThrough({});
            m_camera.setViewpoint(there);
        }

        ~Detour() {
            m_play.setEjected(m_ejected);
            // Another scene has a view of its own.
            if (m_document.path != m_path) return;
            m_camera.setViewpoint(m_viewpoint);
            m_camera.lookThrough(m_through);
        }

        Detour(const Detour& other) = delete;
        Detour& operator=(const Detour& other) = delete;

        Detour(Detour && other) = delete;
        Detour& operator=(Detour && other) = delete;

    private:
        const Document&         m_document;
        CameraControllerSystem& m_camera;
        PlaySession&            m_play;
        const std::string       m_path;
        const EntityId          m_through;
        const EditorViewpoint   m_viewpoint;
        const bool              m_ejected;
};

// A picture on its way.
struct Look {
    std::optional<EditorViewpoint> place;  ///< Where to look from. Empty for the view as it is.

    std::optional<Detour>    detour;   ///< Being there. Empty until the light is made.
    std::filesystem::path    file;     ///< Where the engine writes the frame.
    std::string              words;    ///< Where it was taken from.
    Time                     end;      ///< Of the step that it waits for.
    std::future<std::string> picture;  ///< The JPEG as Base64, or empty when the file could not be read.
};

// The view shows one place at a time, and the engine writes one frame at a time.
std::weak_ptr<Look> g_look;  ///< The picture that is on its way for one of the agents.

bool isOver(Time end) {
    return std::chrono::steady_clock::now() >= end;
}

// A place to look from, by the way to it from what is looked at.
struct Stand {
    glm::vec3 back;             ///< Of unit length.
    float     distance = 0.0f;
};

// From the person's side of it, or from the next side on which nothing is in between.
Stand standFor(const EditorCoreContext& ec, EntityId entity, const glm::vec3& target, float distance) {
    const EditorViewpoint& persons  = ec.cameraController.viewpoint();
    const std::vector<EntityId> own = HierarchyOperations::collectSubtree(ec.world(), entity);
    Stand best;
    for (const float turn : {0.0f, 45.0f, -45.0f, 90.0f, -90.0f, 135.0f, -135.0f, 180.0f}) {
        const glm::quat facing = Math::fromYawPitch(persons.yaw + glm::radians(turn), std::min(persons.pitch, LOOKED_DOWN));
        const glm::vec3 back   = -Math::computeForward(facing);
        const auto between     = ViewPlacement::firstSurface(ec.world(), ec.frame.resources, {target, back}, own);
        if (!between || between->t >= distance) return {back, distance};
        if (between->t > best.distance) best = {back, between->t};
    }
    // Something is on every side, so it stands before the farthest of them.
    return {best.back, best.distance * BEFORE_A_WALL};
}

EditorViewpoint viewpointFor(const EditorCoreContext& ec, const LookArguments& given) {
    const Scene& scene = ec.world();
    glm::vec3 target   = given.at.value_or(glm::vec3(0.0f));
    EditorViewpoint view;
    if (given.entity) {
        const EntityId id = entityNumbered(scene, *given.entity);
        if (!scene.has<Transform>(id)) throw AgentRefusal("entity " + std::to_string(*given.entity) + " is nowhere in the world: it has no Transform");
        const Math::AABB box = ViewFraming::subtreeBox(scene, ec.frame.resources, id);
        const float radius   = std::max(glm::length(box.halfExtent()), SMALLEST_RADIUS);
        target = box.center();
        if (!given.from) {
            const Stand stand = standFor(ec, id, target, ViewFraming::fitDistance(radius, ec.cameraController.fieldOfView()));
            view.position = target + stand.back * stand.distance;
        }
    }
    if (given.from) view.position = *given.from;
    view.focus = glm::distance(view.position, target);
    if (view.focus <= 0.0f) throw AgentRefusal("it cannot look from a place at the same place");
    Math::toYawPitch(target - view.position, view.yaw, view.pitch);
    return view;
}

// The folder of the doors is this user's alone, and so is what is below it.
std::filesystem::path newFile() {
    const std::filesystem::path folder = EditorSettings::agentDoors() / "pictures";
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) throw AgentRefusal("no picture can be written into '" + folder.generic_string() + "': " + ec.message());
    return folder / (std::to_string(std::random_device{}()) + ".png");
}

std::string base64(const std::vector<uint8_t>& bytes) {
    constexpr const char* DIGITS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t at = 0; at < bytes.size(); at += 3) {
        const size_t count = std::min<size_t>(bytes.size() - at, 3);
        uint32_t group     = 0;
        for (size_t i = 0; i < 3; ++i) group = group << 8 | (i < count ? bytes[at + i] : 0u);
        for (size_t digit = 0; digit < 4; ++digit) {
            out += digit <= count ? DIGITS[group >> (18 - 6 * digit) & 63u] : '=';
        }
    }
    return out;
}

void appendTo(void* bytes, void* data, int size) {
    const auto* from = static_cast<const uint8_t*>(data);
    static_cast<std::vector<uint8_t>*>(bytes)->insert(static_cast<std::vector<uint8_t>*>(bytes)->end(), from, from + size);
}

// The file is not needed after this.
std::string jpegOf(const std::filesystem::path& file) {
    const DecodedImage image = decodeImageRGBA(file.string());
    std::error_code ignored;
    std::filesystem::remove(file, ignored);
    if (!image.isValid()) return {};

    const float share = std::min(1.0f, static_cast<float>(LONGEST_SIDE) / static_cast<float>(std::max(image.width, image.height)));
    const auto smaller = [share](uint32_t side) { return std::max(1, static_cast<int>(static_cast<float>(side) * share)); };
    const int width    = smaller(image.width);
    const int height   = smaller(image.height);
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    const int fromWidth  = static_cast<int>(image.width);
    const int fromHeight = static_cast<int>(image.height);
    const bool resized   = stbir_resize_uint8_srgb(image.pixels.data(), fromWidth, fromHeight, 0, pixels.data(), width, height, 0, STBIR_4CHANNEL) != nullptr;

    std::vector<uint8_t> jpeg;
    stbi_flip_vertically_on_write(1);
    if (resized && stbi_write_jpg_to_func(appendTo, &jpeg, width, height, 4, pixels.data(), QUALITY)) return base64(jpeg);
    LOG_ERROR("The picture for an agent could not be written as a JPEG of %d x %d pixels", width, height);
    return {};
}

AgentAnswer encoded(const std::shared_ptr<Look>& look) {
    if (look->picture.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return {{}, false, [look](AgentCall&) { return encoded(look); }};
    }
    std::string picture = look->picture.get();
    if (picture.empty()) return {"The picture could not be read. Read 'log' with level 'Error': it says why.", true};
    return {look->words, false, nullptr, std::move(picture)};
}

// The frame after the one that asked for the picture has drawn it, so the view may go back.
AgentAnswer written(AgentCall& call, const std::shared_ptr<Look>& look) {
    look->detour.reset();
    std::error_code ignored;
    if (std::filesystem::exists(look->file, ignored)) {
        auto encoding = std::make_shared<std::promise<std::string>>();
        look->picture = encoding->get_future();
        Platform::addTask([encoding, file = look->file] { encoding->set_value(jpegOf(file)); });
        return encoded(look);
    }
    if (!isOver(look->end)) return {{}, false, [look](AgentCall& next) { return written(next, look); }};
    call.ec.frame.graphics.consumeScreenshotRequest();
    return {"No picture came. The editor's window may be minimized: ask the person.", true};
}

// Waits for the light first and goes to the place then, so that the person's view is away for a few frames alone. There it waits for what the place itself needs.
AgentAnswer settled(AgentCall& call, const std::shared_ptr<Look>& look) {
    EditorCoreContext& ec = call.ec;
    const FrameContext& frame = ec.frame;
    const bool plays   = ec.play.isPlaying() && !frame.clock.isPaused();
    const bool covered = frame.loading && frame.loading->isShowing();
    const bool ready   = frame.readiness.ready() && assetsLoading(frame.resources) == 0;
    // In a running game the light and the clouds never rest, and at another place the clouds are drawn anew.
    const bool rests = plays || look->detour || (frame.readiness.rests && frame.work.rests());
    const AgentAnswer again{{}, false, [look](AgentCall& next) { return settled(next, look); }};
    if ((covered || !ready || !rests) && !isOver(look->end)) return again;
    if (look->place && !look->detour) {
        letPersonFinish(ec);
        if (ec.cameraController.isNavigating()) throw AgentRefusal("the person moves the view right now. Try again in a moment.");
        if (plays) throw AgentRefusal("the game is being played, so the view stays with it: look without arguments, or wait until it is paused");
        look->detour.emplace(ec, *look->place);
        look->end = std::chrono::steady_clock::now() + LONGEST_LOAD;
        return again;
    }
    look->words = SceneTools::viewWords(call.ec);
    if (!ready) look->words += "Something in it was still loading: look again later.\n";
    look->end        = std::chrono::steady_clock::now() + LONGEST_PICTURE;
    call.ec.pictured = look->detour ? Pictured::Place : Pictured::View;
    call.ec.frame.graphics.saveScreenshot(look->file.string());
    return {{}, false, [look](AgentCall& next) { return written(next, look); }};
}

} // namespace

AgentAnswer look(AgentCall& call, const LookArguments& given) {
    EditorCoreContext& ec = call.ec;
    if (given.entity && given.at) throw AgentRefusal("give 'entity' or 'at', and not both");
    if (given.at && !given.from) throw AgentRefusal("'at' needs 'from'");
    if (given.from && !given.at && !given.entity) throw AgentRefusal("'from' needs 'at' or 'entity'");
    if (!g_look.expired()) return {{}, false, [given](AgentCall& next) { return look(next, given); }};

    const auto taken = std::make_shared<Look>();
    taken->file = newFile();
    taken->end  = std::chrono::steady_clock::now() + LONGEST_LOAD;
    if (given.entity || given.from) taken->place = viewpointFor(ec, given);
    g_look = taken;
    return settled(call, taken);
}

} // namespace Vkm::Engine::PictureTools

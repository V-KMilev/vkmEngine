#include "runner.h"

#include <string>

#include "base/math/rotation.h"
#include "ecs/component/animation/animation_end.h"
#include "ecs/component/physics/character_eye.h"
#include "ecs/component/physics/stance.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "net/net_events.h"

#include "match.h"
#include "paint.h"

using namespace Vkm::Engine;

namespace Paintball {

namespace {

// The one of the three that @p stance takes.
float inStance(Stance stance, float standing, float crouched, float prone) {
    return stance == Stance::Prone ? prone : stance == Stance::Crouched ? crouched : standing;
}

// A body turns with its player's look but never tips.
glm::quat level(const glm::quat& view) {
    float yaw   = 0.0f;
    float pitch = 0.0f;
    Math::toYawPitch(Math::computeForward(view), yaw, pitch);
    return Math::fromYawPitch(yaw, 0.0f);
}

} // namespace

void Runner::onStart() {
    m_eye = findPart(EYE);
    if (const CharacterEye* eye = tryGet<CharacterEye>(m_eye)) m_crouchTime = eye->easeTime;
    // Every end gives it, so the first snapshot finds it here.
    getOrAdd<Moves>();
    // With no fade, so that the first picture has it.
    overlayPose(hold, 0.0f);

    // Heard on the server, and offline at this end. A player takes the paint it names unless another shoots it.
    subscribe([this](const PlayerMessageEvent& said) {
        const auto asked = said.as<AskPaint>();
        Player* player   = tryGet<Player>();
        if (!asked || said.entity != entity() || !player || isWorn(scene(), asked->paint)) return;
        player->paint = asked->paint;
    });
}

void Runner::onUpdate(float) {
    // Not in a tick: one that runs again takes back the marker that it puts in view.
    if (isMine() && !m_viewTaken) takeView();
    const CharacterController* walk = tryGet<CharacterController>();
    if (!walk) return;
    // At every end, as the stance and the coast travel.
    if (walk->sliding() && !m_sliding) playSound(skid);
    m_sliding = walk->sliding();
    // Getting down or up, the body and its arms take as long as the marker is unsteady.
    const Moves* moves  = tryGet<Moves>();
    const bool settling = moves && worldTime() < moves->steadyAt;
    pose(*walk, settling ? proneTime : DEFAULT_FADE);
    // A choice is said once, as a message. The server answers in the replicated Player.
    for (const PaintColor paint : PAINTS) {
        if (!isMine() || !pressed(std::string("Paint/") + Reflect::enumName(paint))) continue;
        playSound(click);
        net().send(AskPaint{paint});
    }
}

void Runner::onFixedUpdate(float) {
    CharacterController* walk = tryGet<CharacterController>();
    const Rigidbody* body = tryGet<Rigidbody>();
    Moves* moves = tryGet<Moves>();
    if (!walk || !body || !moves || !isSimulated()) return;
    const double now = worldTime();
    const bool prone = walk->stance == Stance::Prone;
    if (prone != moves->prone) moves->steadyAt = now + proneTime;
    moves->prone = prone;
    // The rest runs from a slide's end.
    if (walk->sliding()) moves->slideReady = now + slideRest;

    // Out, or outside play, it stands where it is.
    const Player* player = tryGet<Player>();
    const Match* match = findInScene<Match>();
    const bool free = (!player || player->state != PlayerState::Out) && (!match || match->live());
    const float speed = inStance(walk->stance, held("Run") ? runSpeed : walkSpeed, crouchSpeed, crawlSpeed);
    // Crouch pressed at a run slides, unless the run was let go of already. Prone toggles: Prone lies down, and Prone, Jump or Crouch gets up.
    const glm::vec3 way    = alongView(axis("Move/Right"), axis("Move/Forward"));
    const glm::vec3 moving = body->linearVelocity - walk->groundVelocity;
    const bool upright = walk->stance == Stance::Standing;
    const bool running = held("Run") && upright && way != glm::vec3(0.0f) && glm::length(glm::vec2(moving.x, moving.z)) > walkSpeed;
    const bool rise = pressed("Prone") || pressed("Jump") || pressed("Crouch");
    const bool lying = prone ? !rise : pressed("Prone");
    const Stance wanted = lying ? Stance::Prone : held("Crouch") ? Stance::Crouched : Stance::Standing;
    walk->wantedStance   = free ? wanted : Stance::Standing;
    walk->slideRequested = free && running && pressed("Crouch") && now >= moves->slideReady;
    walk->moveInput      = way * (free ? speed : 0.0f);
    walk->jumpRequested  = free && pressed("Jump") && !prone;
    get<Transform>().rotation = level(command().view);

    // Getting down or up, the eye takes as long as the body.
    if (CharacterEye* eye = tryGet<CharacterEye>(m_eye)) {
        const bool slow = prone || lying || now < moves->steadyAt;
        eye->easeTime = slow ? proneTime : m_crouchTime;
        eye->drop     = walk->sliding() ? slideDrop : 0.0f;
    }
}

// Every end poses the body by its speed and stance, with the marker in its arms. One that is out takes the hit, then stands with a hand up.
void Runner::pose(const CharacterController& walk, float fade) {
    const Player* player = tryGet<Player>();
    const bool out  = player && player->state == PlayerState::Out;
    const bool bare = out || walk.stance == Stance::Prone;
    overlayPose(bare ? AnimationClipHandle{} : AnimationClipHandle{hold}, fade);
    if (out)                 playAnimationThen(putOut, handUp, fade);
    else if (walk.sliding()) playAnimation(slide, fade, AnimationEnd::Hold);
    else if (walk.airborne)  playAnimation(fall, fade);
    else                     playBySpeed(walk.measuredSpeed, walk.stance, fade);
}

void Runner::takeView() {
    const EntityId lens   = camera();
    FollowCamera*  follow = tryGet<FollowCamera>(lens);
    if (!follow) return;
    follow->target = m_eye;
    forEachPartWith<Mesh>([](EntityId, Mesh& mesh) { mesh.seenBy = SeenBy::AllButEye; });
    instantiate(view, Transform{}, lens);
    input().setCursorMode(Vkm::Platform::CursorMode::Disabled);
    m_viewTaken = true;
}

} // namespace Paintball

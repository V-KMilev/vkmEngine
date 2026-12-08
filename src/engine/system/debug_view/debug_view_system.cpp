#include "system/debug_view/debug_view_system.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/math/axes.h"
#include "base/math/rotation.h"
#include "debug/draw/debug_draw.h"
#include "base/profiler.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/audio/audio_listener.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/joint_ends.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/reflection_probe.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/resource_manager.h"
#include "core/frame/hidden_set.h"
#include "core/frame/pose_buffer.h"
#include "core/frame/visibility.h"
#include "core/player_settings.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t MAX_DRAWN_PROBES = 4096;  ///< With more probes than this, only the volume's box is drawn.

constexpr uint32_t MAX_DRAWN_TRIANGLES = 2048;  ///< The most triangles drawn for one mesh collider. With more, only every n-th is drawn.

constexpr float CONE_REACH = 1.0f;  ///< How far up a cone emitter's spray is drawn, in meters.

const float CONE_WIDEST = glm::radians(80.0f);  ///< The widest angle that a cone's opening is drawn with.

constexpr float FRUSTUM_INFILL = 0.6f;  ///< The share of its color that a camera's inner lines have.

constexpr float JOINT_OFF_SHARE = 0.35f;  ///< The share of its color that a joint has when it is off.

struct View {
    const FrameContext& ctx;
    DebugDraw&          draw;
    const DebugFocus&   focus;
    EntityId            eye;  ///< The camera that the frame is drawn through.

    bool detailed(EntityId id) const { return !focus.detailForFocusOnly || focus.has(id); }

    bool hides(EntityId id) const { return isHidden(ctx.hidden, id); }

    DebugPalette::Color tint(EntityId id, DebugPalette::Color color) const {
        return focus.has(id) ? DebugPalette::HIGHLIGHT : color;
    }

    DebugStyle style(EntityId id, DebugPalette::Color color, DebugCategory category, float points) const {
        return DebugStyle(tint(id, color)).in(category).wide(focus.has(id) ? points + 0.5f : points);
    }
};

void drawLights(const View& view) {
    const Scene& scene = view.ctx.scene;
    scene.forEach<Light, Transform>([&](EntityId id, const Light& light, const Transform& tf) {
        if (view.hides(id)) return;
        const DebugPalette::Color color = view.tint(id, DebugPalette::ofLight(light.color));
        const DebugStyle line = DebugStyle(color).in(DebugCategory::Lights);

        const glm::vec3 pos = resolvedWorldPosition(scene, id, tf);
        const glm::quat rot = resolvedWorldRotation(scene, id, tf);
        const glm::vec3 dir = Math::computeForward(rot);
        const float radius  = std::max(0.05f, light.radius);
        DebugDraw& draw     = view.draw;

        switch (light.type) {
            case LightType::Directional: {
                constexpr float RAY_LENGTH = 1.5f;
                constexpr float SPREAD     = 0.18f;
                glm::vec3 right;
                glm::vec3 up;
                Math::orthoBasis(dir, right, up);
                draw.circle(pos, right, up, 0.10f, DebugStyle(line).wide(1.5f));
                const glm::vec3 offsets[3] = {
                    glm::vec3(0.0f),
                    right * SPREAD + up * SPREAD * 0.5f,
                    right * -SPREAD + up * SPREAD * 0.5f,
                };
                for (const glm::vec3& offset : offsets) {
                    draw.arrow(pos + offset, pos + offset + dir * RAY_LENGTH, DebugStyle(line).wide(2.0f));
                }
                break;
            }
            case LightType::Point:
                if (view.detailed(id)) draw.sphere(pos, radius, DebugStyle(line).wide(1.0f));
                break;
            case LightType::Spot:
                if (!view.detailed(id)) {
                    draw.arrow(pos, pos + dir * 0.5f, line);
                    break;
                }
                draw.cone(pos, dir * radius, light.outerConeAngle, DebugStyle(line).wide(1.0f));
                break;
            case LightType::Count: break;
        }
    });
}

void drawProbes(const View& view) {
    const Scene& scene = view.ctx.scene;
    const DebugPalette::Color probe = DebugPalette::of(DebugCategory::Probes);

    const auto drawProbe = [&](EntityId id, const ReflectionProbe& p, const Transform& tf) {
        if (view.hides(id)) return;
        const glm::vec3 pos = resolvedWorldPosition(scene, id, tf);
        view.draw.box(pos, p.halfExtents, view.style(id, probe, DebugCategory::Probes, 1.5f));
    };
    scene.forEach<ReflectionProbe, Transform>(drawProbe);

    const auto drawVolume = [&](EntityId id, const IrradianceVolume& volume, const Transform& tf) {
        if (view.hides(id)) return;
        const glm::vec3  pos   = resolvedWorldPosition(scene, id, tf);
        const DebugStyle style = view.style(id, DebugPalette::IRRADIANCE_VOLUME, DebugCategory::Probes, 1.5f);
        view.draw.box(pos, volume.halfExtents, style);
        if (!view.detailed(id)) return;

        // Clamped, because the product of the raw values can overflow.
        const glm::uvec3 res = IrradianceVolume::clampedResolution(volume);
        if (res.x * res.y * res.z > MAX_DRAWN_PROBES) return;
        const glm::vec3  boxMin = pos - volume.halfExtents;
        const glm::vec3  size   = volume.halfExtents * 2.0f;
        const DebugStyle dot    = DebugStyle(style).wide(1.0f);
        for (uint32_t z = 0; z < res.z; ++z) {
            for (uint32_t y = 0; y < res.y; ++y) {
                for (uint32_t x = 0; x < res.x; ++x) {
                    view.draw.point(boxMin + size * ((glm::vec3(x, y, z) + 0.5f) / glm::vec3(res)), dot);
                }
            }
        }
    };
    scene.forEach<IrradianceVolume, Transform>(drawVolume);
}

// Never scaled, as in ParticleSystem.
void drawEmitShape(
    DebugDraw& draw,
    const ParticleEmitter& emitter,
    const glm::vec3& pos,
    const glm::quat& rot,
    const DebugStyle& style
) {
    const float     r = emitter.radius;
    const glm::vec3 x = rot * Math::WORLD_RIGHT;
    const glm::vec3 y = rot * Math::WORLD_UP;
    const glm::vec3 z = rot * -Math::WORLD_FORWARD;
    switch (emitter.shape) {
        case EmitShape::Sphere:
            draw.circle(pos, x, z, r, style);
            draw.circle(pos, x, y, r, style);
            draw.circle(pos, z, y, r, style);
            break;
        case EmitShape::Hemisphere:
            draw.circle(pos, x, z, r, style);
            draw.arc(pos, x, y, r, 0.0f, glm::pi<float>(), style);
            draw.arc(pos, z, y, r, 0.0f, glm::pi<float>(), style);
            break;
        case EmitShape::Disc:
            draw.circle(pos, x, z, r, style);
            break;
        case EmitShape::Cone: {
            // The disc that the particles leave from, and the spray at CONE_REACH above it.
            const glm::vec3 up  = pos + y * CONE_REACH;
            const float     top = r + CONE_REACH * std::tan(std::min(emitter.angle, CONE_WIDEST));
            draw.circle(pos, x, z, r, style);
            draw.circle(up, x, z, top, style);
            for (const glm::vec3& side : {x, -x, z, -z}) draw.line(pos + side * r, up + side * top, style);
            break;
        }
        case EmitShape::Box:
            draw.box(pos, emitter.halfExtents, rot, style);
            break;
        case EmitShape::Point:
        case EmitShape::Count:
            break;
    }
}

void drawEffects(const View& view) {
    const Scene& scene = view.ctx.scene;

    scene.forEach<Decal, Transform>([&](EntityId id, const Decal&, const Transform& tf) {
        if (view.hides(id) || !view.detailed(id)) return;
        // The Transform's scale is the size of the projection box.
        const glm::vec3  pos   = resolvedWorldPosition(scene, id, tf);
        const glm::quat  rot   = resolvedWorldRotation(scene, id, tf);
        const glm::vec3  scale = resolvedWorldScale(scene, id, tf);
        const DebugStyle style = view.style(id, DebugPalette::DECAL, DebugCategory::Effects, 1.5f);
        view.draw.box(pos, scale * 0.5f, rot, style);
        view.draw.line(pos, pos + Math::computeForward(rot) * (scale.z * 0.75f), style);
    });

    const DebugPalette::Color emitterColor = DebugPalette::of(DebugCategory::Effects);
    const auto drawEmitter = [&](EntityId id, const ParticleEmitter& emitter, const Transform& tf) {
        if (view.hides(id)) return;
        const glm::mat4 model = resolvedWorldMatrix(scene, id, tf);
        const glm::vec3  pos(model[3]);
        const DebugStyle style = view.style(id, emitterColor, DebugCategory::Effects, 1.5f);
        if (view.detailed(id)) drawEmitShape(view.draw, emitter, pos, Math::worldRotationOf(model), style);

        // These shapes send their particles along +Y.
        const glm::vec3 up(model[1]);
        const bool aimed = emitter.shape == EmitShape::Cone || emitter.shape == EmitShape::Box
            || emitter.shape == EmitShape::Hemisphere;
        if (aimed && glm::length(up) > 1e-4f) view.draw.line(pos, pos + glm::normalize(up) * 0.75f, style);
    };
    scene.forEach<ParticleEmitter, Transform>(drawEmitter);
}

void drawAudio(const View& view) {
    const Scene& scene = view.ctx.scene;
    const DebugPalette::Color audio  = DebugPalette::of(DebugCategory::Audio);
    const DebugPalette::Color silent = DebugPalette::QUIET_AUDIO;
    const DebugStyle inner = DebugStyle(audio).in(DebugCategory::Audio).wide(1.0f);
    const DebugStyle outer = DebugStyle(silent).in(DebugCategory::Audio).wide(1.0f);

    // AudioSystem plays a source without a Transform at the origin, but nobody chose that place.
    scene.forEach<AudioSource, Transform>([&](EntityId id, const AudioSource& source, const Transform& tf) {
        if (!source.spatial || !view.detailed(id) || view.hides(id)) return;
        // A far distance that is not above the near one turns the falloff off, and the spheres show that.
        const glm::vec3 pos = resolvedWorldPosition(scene, id, tf);
        view.draw.sphere(pos, std::max(0.05f, source.minDistance), inner);
        view.draw.sphere(pos, std::max(0.05f, source.maxDistance), outer);
    });

    const EntityId ear = findActiveListener(scene);
    scene.forEach<AudioListener, Transform>([&](EntityId id, const AudioListener&, const Transform& tf) {
        if (id == view.eye || view.hides(id)) return;
        // The others hear nothing.
        const DebugPalette::Color color = id == ear ? audio : silent;
        const glm::vec3 pos = resolvedWorldPosition(scene, id, tf);
        const glm::quat rot = resolvedWorldRotation(scene, id, tf);
        const DebugStyle style = view.style(id, color, DebugCategory::Audio, 1.5f);
        view.draw.arrow(pos, pos + Math::computeForward(rot) * 0.8f, style);
    });
}

void drawCameras(const View& view) {
    const Scene& scene = view.ctx.scene;
    const DebugPalette::Color camera = DebugPalette::of(DebugCategory::Cameras);
    const glm::mat4& shown = view.ctx.visibility->camera.projection;
    // The shape of the view it is seen in, not of its own picture.
    const float aspect = shown[0][0] != 0.0f ? shown[1][1] / shown[0][0] : 16.0f / 9.0f;

    scene.forEach<Camera, Transform>([&](EntityId id, const Camera& cam, const Transform& tf) {
        if (id == view.eye || view.hides(id)) return;
        const DebugStyle outline = view.style(id, camera, DebugCategory::Cameras, 1.0f);
        const DebugStyle dim     = DebugStyle(view.tint(id, camera).faded(FRUSTUM_INFILL))
            .in(DebugCategory::Cameras)
            .wide(1.0f);

        Transform pose = tf;
        pose.position  = resolvedWorldPosition(scene, id, tf);
        pose.rotation  = resolvedWorldRotation(scene, id, tf);
        const glm::mat4 lens    = Camera::computeProjection(cam, aspect, view.ctx.player.settings().fieldOfView);
        const glm::mat4 toWorld = glm::inverse(lens * Transform::computeView(pose));
        const auto corner = [&](float x, float y, float z) {
            const glm::vec4 world = toWorld * glm::vec4(x, y, z, 1.0f);
            return glm::vec3(world) / world.w;
        };
        // Top right, top left, bottom left, bottom right.
        glm::vec3 nearFace[4];
        glm::vec3 farFace[4];
        const glm::vec2 corners[4] = {{1.0f, 1.0f}, {-1.0f, 1.0f}, {-1.0f, -1.0f}, {1.0f, -1.0f}};
        for (int i = 0; i < 4; ++i) {
            nearFace[i] = corner(corners[i].x, corners[i].y, -1.0f);
            farFace[i]  = corner(corners[i].x, corners[i].y, 1.0f);
        }

        DebugDraw& draw = view.draw;
        if (cam.projection == ProjectionType::Perspective) {
            for (const glm::vec3& c : nearFace) draw.line(pose.position, c, dim);
        }
        draw.polyline(nearFace, 4, dim, true);
        for (int i = 0; i < 4; ++i) draw.line(nearFace[i], farFace[i], outline);
        draw.polyline(farFace, 4, outline, true);

        // A small roof on the far face's top edge shows which way is up.
        const glm::vec3 top    = (farFace[0] + farFace[1]) * 0.5f;
        const glm::vec3 across = (farFace[0] - farFace[1]) * 0.08f;
        const glm::vec3 up     = (farFace[1] - farFace[2]) * 0.12f;
        const glm::vec3 tab[3] = {top - across, top + up, top + across};
        draw.polyline(tab, 3, outline, true);
    });
}

void drawTriangles(
    DebugDraw& draw,
    const Physics::TriangleMesh& triangles,
    const glm::vec3& center,
    const glm::mat3& turn,
    const DebugStyle& style
) {
    const uint32_t count = triangles.triangleCount();
    const uint32_t step  = count / MAX_DRAWN_TRIANGLES + 1;
    for (uint32_t t = 0; t < count; t += step) {
        glm::vec3 corners[3];
        triangles.corners(t, corners);
        for (glm::vec3& corner : corners) corner = center + turn * corner;
        draw.polyline(corners, 3, style, true);
    }
}

// Drawn for hidden entities too, because a hidden body still collides.
void drawColliders(const View& view) {
    const Scene& scene = view.ctx.scene;
    const DebugPalette::Color collider = DebugPalette::of(DebugCategory::Colliders);

    // As in physics, without the scale.
    scene.forEach<Collider, Transform>([&](EntityId id, const Collider& col, const Transform& tf) {
        if (!col.enabled) return;
        const glm::vec3 pos    = resolvedWorldPosition(scene, id, tf);
        const glm::quat rot    = resolvedWorldRotation(scene, id, tf);
        const glm::mat3 turn   = glm::mat3_cast(rot);
        const DebugStyle style = view.style(id, collider, DebugCategory::Colliders, 1.5f);
        for (const ColliderPart& part : col.parts) {
            const glm::vec3 center = pos + turn * part.center;
            switch (part.shape) {
                case ColliderShape::Box:
                    view.draw.box(center, part.halfExtents, rot, style);
                    break;
                case ColliderShape::Capsule:
                    view.draw.capsule(center, rot, part.radius, part.halfHeight, style);
                    break;
                case ColliderShape::Mesh: {
                    const Physics::TriangleMesh& mesh = *physicsPartOf(scene, id, part).mesh;
                    drawTriangles(view.draw, mesh, center, turn, DebugStyle(style).wide(1.0f));
                    break;
                }
                // The terrain itself shows where it collides.
                case ColliderShape::Terrain:
                case ColliderShape::Count:
                    break;
            }
        }
    });
}

void drawJoints(const View& view) {
    const Scene& scene = view.ctx.scene;
    scene.forEach<Joint, Transform>([&](EntityId id, const Joint& joint, const Transform& tf) {
        const bool focused = view.focus.has(id) || (joint.connected && view.focus.has(joint.connected));
        // When the other end has no Rigidbody, the line goes to the fixed point that holds the body.
        const JointEnds ends = jointEnds(scene, id, joint, tf);
        const DebugPalette::Color color = focused ? DebugPalette::HIGHLIGHT : DebugPalette::JOINT;
        const DebugStyle style = DebugStyle(ends.other ? color : color.faded(JOINT_OFF_SHARE))
            .in(DebugCategory::Colliders);
        view.draw.point(ends.own, style);
        if (!ends.other) return;
        view.draw.line(ends.own, *ends.other, style);
        view.draw.point(*ends.other, style);
    });
}

void drawSkeletons(const View& view, std::vector<glm::mat4>& world) {
    const PoseBuffer* poses = view.ctx.poses;
    if (!poses) return;
    const Scene& scene = view.ctx.scene;
    const ResourceManager& resources = view.ctx.resources;
    const std::vector<glm::mat4>& global = poses->global();
    const DebugPalette::Color rig = DebugPalette::of(DebugCategory::Skeletons);

    scene.forEach<Animator, Transform>([&](EntityId id, const Animator& animator, const Transform& tf) {
        const PoseSlice* slice = poses->sliceOf(id);
        if (!slice || slice->count == 0 || view.hides(id)) return;
        if (!animator.skeleton || !resources.isAlive(animator.skeleton)) return;
        const SkeletonAsset& skeleton = resources.get(animator.skeleton);
        if (skeleton.bones.size() != slice->count) return;

        const glm::mat4  model = resolvedWorldMatrix(scene, id, tf);
        const DebugStyle bone  = view.style(id, rig, DebugCategory::Skeletons, 1.5f);
        const DebugStyle joint = DebugStyle(bone).wide(1.25f);
        world.resize(slice->count);
        glm::vec3 lowest(std::numeric_limits<float>::max());
        glm::vec3 highest(std::numeric_limits<float>::lowest());
        for (uint32_t b = 0; b < slice->count; ++b) {
            world[b] = model * global[slice->first + b];
            const glm::vec3 origin(world[b][3]);
            lowest  = glm::min(lowest, origin);
            highest = glm::max(highest, origin);
            const int32_t parent = skeleton.bones[b].parent;
            if (parent >= 0) view.draw.line(glm::vec3(world[parent][3]), origin, bone);
            // A bone without a parent has no line.
            view.draw.point(origin, joint);
        }

        // The axes show which way each bone faces.
        if (!view.detailed(id)) return;
        const glm::vec3 extent = highest - lowest;
        const float length     = std::max(0.05f * std::max({extent.x, extent.y, extent.z}), 1e-3f);
        const DebugStyle axes  = DebugStyle(bone).wide(1.5f);
        for (uint32_t b = 0; b < slice->count; ++b) view.draw.axes(world[b], length, axes);
    });
}

void drawBounds(const View& view) {
    const RenderObjects& objects = view.ctx.visibility->objects;
    const DebugStyle style = DebugStyle(DebugCategory::Bounds);
    for (const uint32_t object : objects.visible) {
        const Math::AABB& box = objects.bounds[object];
        if (box.min != box.max) view.draw.bounds(box.min, box.max, style);
    }
}

void drawSelection(const View& view, std::vector<Math::AABB>& boxes) {
    const std::vector<EntityId>& entities = view.focus.entities;
    if (entities.empty()) return;
    boxes.assign(entities.size(), Math::AABB::empty());
    const Visibility& visibility = *view.ctx.visibility;
    const auto hold = [&](const std::vector<uint32_t>& objects) {
        for (const uint32_t object : objects) {
            HierarchyOperations::forSelfAndAncestors(view.ctx.scene, visibility.entities[object], [&](EntityId id) {
                if (const auto at = view.focus.indexOf(id)) boxes[*at].expand(visibility.objects.bounds[object]);
                return true;
            });
        }
    };
    // In view or not, so that a box holds still as the view turns; what only the eye sees is among the visible alone.
    hold(visibility.objects.scene);
    hold(visibility.objects.visible);

    const DebugStyle primary = DebugStyle(DebugCategory::Selection);
    const DebugStyle other   = DebugStyle(DebugPalette::SECONDARY).in(DebugCategory::Selection);
    for (size_t i = 0; i < entities.size(); ++i) {
        if (!boxes[i].valid()) continue;
        view.draw.bounds(boxes[i].min, boxes[i].max, entities[i] == view.focus.primary ? primary : other);
    }
}

} // namespace

void DebugViewSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("DebugViewSystem");
    if (!ctx.debug || !ctx.visibility || !ctx.visibility->hasCamera) return;

    DebugDraw& draw = *ctx.debug;
    const View view{ctx, draw, draw.focus(), ctx.visibility->cameraEntity};
    if (draw.shown(DebugCategory::Lights))    drawLights(view);
    if (draw.shown(DebugCategory::Probes))    drawProbes(view);
    if (draw.shown(DebugCategory::Effects))   drawEffects(view);
    if (draw.shown(DebugCategory::Audio))     drawAudio(view);
    if (draw.shown(DebugCategory::Cameras))   drawCameras(view);
    if (draw.shown(DebugCategory::Colliders)) drawColliders(view);
    if (draw.shown(DebugCategory::Colliders)) drawJoints(view);
    if (draw.shown(DebugCategory::Skeletons)) drawSkeletons(view, m_bones);
    if (draw.shown(DebugCategory::Bounds))    drawBounds(view);
    if (draw.shown(DebugCategory::Selection)) drawSelection(view, m_boxes);
}

} // namespace Vkm::Engine

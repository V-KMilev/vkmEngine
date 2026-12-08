#pragma once

namespace Vkm::Engine {

class ResourceManager;
class Scene;

/**
 * @brief Whether the world's ticks wait for what a Collider or a Water is made of: its mesh's decode, or a collider's triangles built off the frame (CollisionMeshes).
 *
 * Ticked meanwhile, a body would fall through it. Both end: a decode lands or fails, and a mesh that keeps changing holds a tick for one build. A mesh only drawn holds nothing, nor does a terrain's ground.
 *
 * @param scene     The world; its colliders and water are walked each time.
 * @param resources Holds their meshes.
 * @return True while something they need is not yet made.
 */
bool ticksWait(const Scene& scene, const ResourceManager& resources);

} // namespace Vkm::Engine

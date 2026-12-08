#pragma once

#include <vector>

#include "base/math/random.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "system/script/behavior_api.h"
#include "ecs/entity.h"

namespace Arena {

namespace Engine = Vkm::Engine;

/**
 * @brief A profiling load: one scene that drives every engine subsystem at once.
 *
 * It is built to be captured in Tracy. The first play tick generates the world from a fixed seed, so every machine gets the same load. Most of the numbers below are read once at build, so a change needs play to restart.
 *
 * The camera loop runs on simulated seconds, so compare spans of the loop, not frame numbers. F holds the camera, and the number keys toggle subsystems (@ref readInput).
 */
class StressArena : public Engine::Behavior<StressArena> {
    public:
        void onStart() override;
        void onFixedUpdate(float dt) override;
        void onUpdate(float dt) override;

    public:
        int propCount  = 4000;
        int towerCount = 180;
        int lightCount = 220;

        int shadowLights = 2;

        int emitterCount     = 40;
        int decalCount       = 80;
        int physicsBodies    = 220;
        int animatedCount    = 1500;
        int uiWidgetCount    = 48;
        int reflectionProbes = 4;
        int uniqueMaterials  = 12;

        int   movingLights     = 90;
        int   droneCount       = 40;
        float debrisRate       = 45.0f;
        float blastInterval    = 6.0f;
        int   pulsingMaterials = 6;

        bool lodEnabled = true;

        bool  scriptedCamera    = true;
        float cameraLoopTime    = 48.0f;
        float cameraCutInterval = 0.0f;

        // Unit shapes, scaled. The Mid and Low ones are the round shapes' levels for far distances.
        Engine::AssetRef<Engine::MeshAsset> cube;
        Engine::AssetRef<Engine::MeshAsset> sphere;
        Engine::AssetRef<Engine::MeshAsset> cylinder;
        Engine::AssetRef<Engine::MeshAsset> sphereMid;
        Engine::AssetRef<Engine::MeshAsset> sphereLow;
        Engine::AssetRef<Engine::MeshAsset> cylinderMid;
        Engine::AssetRef<Engine::MeshAsset> cylinderLow;

        Engine::PrefabRef hud;

    private:
        /**
         * @brief A light that orbits with its visible fixture.
         */
        struct PatrolLight {
            Engine::EntityId entity;
            Engine::EntityId fixture;  ///< The glowing sphere at the light.
            float            radius;
            float            height;
            float            speed;    ///< Radians per second.
            float            phase;
            float            bobAmp;   ///< How far the light sways up and down, in meters.
        };

        /**
         * @brief A flyer of a body, an arm and a rotor, which may carry a lamp.
         *
         * Code moves only the body.
         */
        struct Drone {
            Engine::EntityId body;
            Engine::EntityId lamp;  ///< The spot light under the body, or null when the drone has none.
            float            radius;
            float            height;
            float            speed;
            float            phase;
        };

    private:
        void buildMaterials();
        void buildGround();
        void buildTowers();
        void buildProps();
        void buildLights();
        void buildEmitters();
        void buildDecals();
        void buildProbes();
        void buildPhysics();
        void buildDrones();
        void buildUI();

        Engine::EntityId spawnMesh(
            Engine::MeshHandle mesh,
            Engine::MaterialHandle material,
            const char* name,
            const glm::vec3& position,
            const glm::vec3& scale
        );
        Engine::MaterialHandle makeMaterial(const Engine::MaterialAsset& source, const char* name);

        void readInput();
        void updateCamera(float dt);
        void updatePhysics();
        void updatePatrolLights();
        void updateDrones();
        void updateDebris(float dt);
        void updateBlast(float dt);
        void updateMaterialPulse();
        void refreshUI(float dt);

        void setLightsEnabled(bool enabled);
        void setShadowsEnabled(bool enabled);
        void setPropsVisible(bool visible);
        void setParticlesEnabled(bool enabled);
        void setPhysicsEnabled(bool enabled);
        void setAnimationsEnabled(bool enabled);
        void setDecalsEnabled(bool enabled);
        void setUIVisible(bool visible);

        // Draw one number per statement. The order of a call's arguments differs between compilers, so two draws in one call would build a different world in each build.
        float frand() { return m_rng.nextFloat(); }
        float frand(float min, float max) { return m_rng.nextFloat(min, max); }

    private:
        Engine::MeshHandle m_cube;
        Engine::MeshHandle m_sphere;
        Engine::MeshHandle m_cylinder;
        Engine::MeshHandle m_sphereMid;  ///< The round shapes' levels for far distances. A cube has none.
        Engine::MeshHandle m_sphereLow;
        Engine::MeshHandle m_cylMid;
        Engine::MeshHandle m_cylLow;

        std::vector<Engine::MaterialHandle> m_propMaterials;  ///< Holds uniqueMaterials materials.
        Engine::MaterialHandle              m_matGroundBand;  ///< The paving for one ground slab shape.
        Engine::MaterialHandle              m_matGroundSide;
        Engine::MaterialHandle              m_matTower;
        Engine::MaterialHandle              m_matGlass;
        Engine::MaterialHandle              m_matChrome;
        Engine::MaterialHandle              m_matEmissive;
        Engine::MaterialHandle              m_matDecal;

        std::vector<Engine::EntityId> m_props;
        std::vector<Engine::EntityId> m_lights;
        std::vector<Engine::EntityId> m_shadowCasters;  ///< The lights that cast, which turning shadows back on restores.
        std::vector<Engine::EntityId> m_emitters;
        std::vector<Engine::EntityId> m_decals;
        std::vector<Engine::EntityId> m_spinners;       ///< The props with an Animation track.
        std::vector<Engine::EntityId> m_bodies;         ///< The bodies in the pit, without the debris.
        std::vector<PatrolLight>      m_patrol;
        std::vector<Drone>            m_drones;
        std::vector<Engine::EntityId> m_debris;
        std::vector<Engine::EntityId> m_uiWidgets;

        Engine::EntityId m_camera{};
        Engine::EntityId m_hudCanvas{};
        Engine::EntityId m_uiStats{};    ///< The frame timing text.
        Engine::EntityId m_uiToggles{};  ///< The toggles' state.

        bool  m_built       = false;
        float m_camTime     = 0.0f;  ///< Seconds along the camera's loop.
        float m_statsTimer  = 0.0f;  ///< Seconds since the HUD was rewritten.
        int   m_frames      = 0;     ///< Frames since the HUD was rewritten.
        float m_motionTime  = 0.0f;  ///< Seconds of scripted motion.
        float m_debrisAccum = 0.0f;  ///< Debris owed, as a fraction of a piece.
        float m_blastTimer  = 0.0f;
        float m_cutTimer    = 0.0f;

        bool m_lightsOn     = true;
        bool m_shadowsOn    = true;
        bool m_propsOn      = true;
        bool m_particlesOn  = true;
        bool m_physicsOn    = true;
        bool m_animationsOn = true;
        bool m_decalsOn     = true;
        bool m_fogOn        = true;
        bool m_uiOn         = true;

        Engine::Math::Rng m_rng;  ///< Places the layout, from a fixed seed. Used only while building.

        Engine::Math::Rng m_churnRng;  ///< The random stream for play, drawn from on the fixed tick, so a run is the same at any frame rate.
};

} // namespace Arena

VKM_BEHAVIOR(::Arena::StressArena)
    VKM_F(propCount, "Instanced props: VisibilitySystem, the renderer's instancing, the Forward pass.")
    VKM_F(towerCount, "Box-stack occluders, for the DepthPrepass and GTAO passes.")
    VKM_F(lightCount, "Point + spot lights: ClusterCull and the forward per-cluster loop.")
    VKM_F(
        shadowLights,
        "Static point lights that cast, out of lightCount. Past the backend's budget of point-light "
        "shadows the surplus draws unshadowed and the backend warns once."
    )
    VKM_F(emitterCount, "Emitters, half additive: ParticleSystem and the Particles pass.")
    VKM_F(decalCount, "Ground decals: the Decals pass, which re-reads depth per projector.")
    VKM_F(physicsBodies, "Bodies in the central pit: PhysicsSystem, broadphase to solver.")
    VKM_F(animatedCount, "Props with a track: AnimationSystem, and the transforms it dirties.")
    VKM_F(uiWidgetCount, "HUD widgets laid out every frame: UISystem and the UI pass.")
    VKM_F(reflectionProbes, "Reflection probes; each bakes six faces when it first appears.")
    VKM_F(
        uniqueMaterials,
        "Distinct material instances the props draw from. Decides how well the draw sort batches: toward "
        "propCount, every prop breaks a batch. The palette has a floor of one, since props pick by "
        "`i % size`."
    )
    VKM_F(
        movingLights,
        "Lights that patrol an orbit instead of standing still. Moving lights force a real cluster rebin "
        "every frame."
    )
    VKM_F(
        droneCount,
        "Articulated flyers circulating over the block. Three-deep rigs that give HierarchySystem real work "
        "(the props are all roots), change the visibility set, and some carry a shadowed spot."
    )
    VKM_F(
        debrisRate,
        "Debris pieces spawned per second, each destroyed seconds later. Entity churn: SparseSet "
        "insert/remove, SlotAllocator recycling, and a drawable list that changes size every frame."
    )
    VKM_F(
        blastInterval,
        "Seconds between radial impulses that blast the physics pile apart. A settled pile costs nothing. "
        "Zero disables it."
    )
    VKM_F(
        pulsingMaterials,
        "Materials whose emission is rewritten (and committed) every frame. Drives the version-gated GPU "
        "re-upload path."
    )
    VKM_F(
        cameraCutInterval,
        "Seconds between hard camera cuts to another point on the loop. Replaces the whole visibility set at "
        "once: a deliberate spike, so 0 (off) by default."
    )
    VKM_F(scriptedCamera, "Fly the camera loop; F toggles.")
    VKM_F(cameraLoopTime, "Seconds per circuit.")
    VKM_F(
        lodEnabled,
        "Give the round props distance-selected geometry. Off makes every prop draw its highest level "
        "always."
    )
    VKM_F(cube, "The block props, towers, walls, bodies and drones are built of.")
    VKM_F(sphere, "The round prop, and the lights' fixtures.")
    VKM_F(cylinder, "The column prop, the braziers and the drones' rotors.")
    VKM_F(sphereMid, "The round prop's middle level.")
    VKM_F(sphereLow, "The round prop's far level.")
    VKM_F(cylinderMid, "The column prop's middle level.")
    VKM_F(cylinderLow, "The column prop's far level.")
    VKM_F(hud, "The HUD's canvas and its Stats and Toggles lines, which the widgets join.")
VKM_REFLECT_END()

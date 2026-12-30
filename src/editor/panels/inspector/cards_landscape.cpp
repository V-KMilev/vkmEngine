#include "panels/inspector/cards.h"
#include "panels/inspector/component_cards.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <imgui.h>

#include "core/frame/water/iced_water.h"
#include "ecs/component/audio/ground_sound.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/landscape/water.h"
#include "ecs/component/physics/collider.h"
#include "ecs/settings/environment.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/terrain_asset.h"
#include "ui/widgets/cards.h"
#include "asset_labels.h"
#include "editor_state.h"

namespace Vkm::Engine {

namespace {

// One for each layer from the first, as the layers' order is what pairs them. So only the last can be removed.
void groundSoundRows(Rows<Terrain>& c, CardContext& card, const TerrainAsset& terrain) {
    std::vector<GroundSound>& sounds = c.value().groundSounds;
    c.each<&Terrain::groundSounds>([&](Rows<GroundSound>& entry, size_t i) {
        const bool painted = i < terrain.layers.size();
        const MaterialAsset* layer = painted ? card.resources().tryGet(terrain.layers[i]) : nullptr;
        const std::string named = layer ? assetShortName(layer->name()) : std::string("no material");
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Layer %zu underfoot: %s", i + 1, named.c_str());
        const bool remove = i + 1 == sounds.size() && removeButton("remove", "Remove this layer's sounds");
        entry.row<&GroundSound::step>();
        entry.row<&GroundSound::land>();
        return remove;
    });
    if (sounds.size() < terrain.layers.size() && ImGui::Button("+  Add Ground Sound", ImVec2(-1.0f, 0.0f))) {
        sounds.emplace_back();
        c.edited();
    }
}

// What keeps people off the ice of a water, or null.
const char* iceFault(const Scene& scene, EntityId water) {
    const Mesh* mesh = scene.tryGet<Mesh>(water);
    const Collider* collider = scene.tryGet<Collider>(water);
    if (!collider || collider->isTrigger || !collider->enabled) {
        return "Nobody can stand on its ice: it has no solid Collider. Add a static Rigidbody and a Collider of its mesh.";
    }
    const auto other = [&](const ColliderPart& part) { return part.shape == ColliderShape::Mesh && mesh && part.mesh != mesh->mesh; };
    if (std::any_of(collider->parts.begin(), collider->parts.end(), other)) {
        return "Its ice has another shape than the water, as its Collider was made of another mesh. Press Make Mesh Collider there.";
    }
    return nullptr;
}

} // namespace

CardInfo cardInfo(Tag<Water>) {
    const char* hint = "Makes its mesh water: a pond, a river, the sea";
    return {"Water", AddSection::Landscape, hint, EditorIcon::Water};
}

void drawCard(Rows<Water>& c, CardContext& card) {
    c.row<&Water::waves>();
    c.row<&Water::ripples>();
    c.row<&Water::flow>("%.2f m/s");
    c.row<&Water::depth>("%.1f m");
    c.row<&Water::foam>();
    c.row<&Water::waterline>("%.2f m");
    if (!card.scene().has<Mesh>(card.id)) cardNote(Note::Danger, "Needs a Mesh: its surface is the water.");
    const bool closes = IcedWater::of(c.value(), card.scene().environment().weather.ice).frozen >= IcedWater::CLOSED;
    if (const char* fault = closes ? iceFault(card.scene(), card.id) : nullptr) cardNote(Note::Warning, "%s", fault);
}

CardInfo cardInfo(Tag<Terrain>) {
    return {"Terrain", AddSection::Landscape, nullptr, EditorIcon::Terrain};
}

void drawCard(Rows<Terrain>& c, CardContext& card) {
    c.row<&Terrain::terrain>();
    c.row<&Terrain::castShadows>();
    const TerrainAsset* terrain = card.resources().tryGet(c.value().terrain);
    if (!terrain) {
        cardNote(Note::Danger, "No terrain: this draws nothing.");
        return;
    }
    const uint32_t side = terrain->resolution;
    ImGui::TextDisabled("%u x %u vertices, %.0f m across", side, side, terrain->size);
    groundSoundRows(c, card, *terrain);
    if (ImGui::Button("Edit Terrain", ImVec2(-1.0f, 0.0f))) openTerrain(card.state(), card.id);
}

VKM_COMPONENT_CARD(Water)
VKM_COMPONENT_CARD(Terrain)

} // namespace Vkm::Engine

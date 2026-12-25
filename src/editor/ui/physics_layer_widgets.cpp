#include "ui/physics_layer_widgets.h"

#include <algorithm>
#include <climits>

#include <imgui.h>

#include "ecs/component/physics/rigidbody.h"
#include "ui/widgets/fields.h"

namespace Vkm::Engine {

std::string physicsLayerName(int bit) { return "Layer " + std::to_string(bit + 1); }

namespace {

constexpr int LAYER_BITS = static_cast<int>(sizeof(Rigidbody::layer) * CHAR_BIT);

constexpr int MIN_LAYERS_SHOWN = 8;  ///< A list grows past this to show the highest layer in the mask.

std::string layersListed(uint32_t bits) {
    std::string out;
    int count = 0;
    for (int bit = 0; bit < LAYER_BITS; ++bit) {
        if ((bits & (1u << bit)) == 0) continue;
        if (++count > 2) continue;
        if (!out.empty()) out += ", ";
        out += physicsLayerName(bit);
    }
    if (count > 2) out += " +" + std::to_string(count - 2);
    return out;
}

std::string layersPreview(uint32_t bits) {
    if (bits == ~0u) return "Everything";
    if (bits == 0u) return "Nothing";
    int held = 0;
    for (int bit = 0; bit < LAYER_BITS; ++bit) held += (bits >> bit) & 1u;
    if (held > LAYER_BITS / 2) return "Everything but " + layersListed(~bits);
    return layersListed(bits);
}

int layersShown(uint32_t bits) {
    int shown = MIN_LAYERS_SHOWN;
    if (bits != ~0u) {
        for (int bit = 0; bit < LAYER_BITS; ++bit) {
            if (bits & (1u << bit)) shown = std::max(shown, bit + 1);
        }
    }
    return std::min(shown, LAYER_BITS);
}

} // namespace

bool layerCombo(int* layer, MixedParts mixed) {
    const uint32_t bits = static_cast<uint32_t>(*layer);
    const bool single   = bits != 0u && (bits & (bits - 1u)) == 0u;
    std::string preview = bits == 0u ? "None" : layersPreview(bits);
    if (!single && bits != 0u) preview += " (several)";
    if (!beginCombo("##v", preview.c_str(), EditorIcon::None, mixed)) return false;

    bool changed = false;
    if (ImGui::Selectable("None", bits == 0u) && (mixed != 0 || bits != 0u)) {
        *layer  = 0;
        changed = true;
    }
    for (int bit = 0; bit < layersShown(bits); ++bit) {
        const uint32_t    one  = 1u << bit;
        const std::string name = physicsLayerName(bit) + "##" + std::to_string(bit);
        if (ImGui::Selectable(name.c_str(), bits == one) && (mixed != 0 || bits != one)) {
            *layer  = static_cast<int>(one);
            changed = true;
        }
    }
    ImGui::EndCombo();
    return changed;
}

bool layerMaskCombo(int* mask, MixedParts mixed) {
    uint32_t bits = static_cast<uint32_t>(*mask);
    if (!beginCombo("##v", layersPreview(bits).c_str(), EditorIcon::None, mixed)) return false;

    bool changed = false;
    const ImGuiSelectableFlags stay = ImGuiSelectableFlags_DontClosePopups;
    if (ImGui::Selectable("Everything", bits == ~0u, stay) && (mixed != 0 || bits != ~0u)) {
        bits    = ~0u;
        changed = true;
    }
    if (ImGui::Selectable("Nothing", bits == 0u, stay) && (mixed != 0 || bits != 0u)) {
        bits    = 0u;
        changed = true;
    }
    ImGui::Separator();
    for (int bit = 0; bit < layersShown(bits); ++bit) {
        const uint32_t one = 1u << bit;
        const std::string name = physicsLayerName(bit) + "##" + std::to_string(bit);
        bool on = (bits & one) != 0u;
        if (checkbox(name.c_str(), &on)) {
            bits ^= one;
            changed = true;
        }
    }
    ImGui::EndCombo();
    if (changed) *mask = static_cast<int>(bits);
    return changed;
}

} // namespace Vkm::Engine

#include "undo/asset_commands.h"

#include <algorithm>
#include <cstring>
#include <limits>

#include "resource/resource_manager.h"
#include "undo/command_stack.h"

namespace Vkm::Engine {

namespace {

constexpr const char* GONE = "its asset is gone";

} // namespace

// swapValue() raises the asset's version, which the caches of its pictures watch.
void MaterialEditCommand::step(EditorState& state, const MaterialAsset& value) {
    if (!m_resources->isAlive(m_handle)) return skipStep(state, m_label, GONE);
    MaterialAsset next = value;
    m_resources->swapValue(m_handle, next);
}

void MaterialEditCommand::redo(Scene&, EditorState& state) {
    step(state, m_after);
}

void MaterialEditCommand::undo(Scene&, EditorState& state) {
    if (m_resources->isAlive(m_handle)) m_after = MaterialAsset(m_resources->get(m_handle));
    step(state, m_before);
}

bool MaterialEditCommand::tryMerge(Command& incoming) {
    auto* p = dynamic_cast<MaterialEditCommand*>(&incoming);
    // The asset already holds the incoming edit.
    return p && p->m_handle == m_handle;
}

void TerrainEditCommand::step(EditorState& state, const TerrainAsset& value) {
    if (!m_resources->isAlive(m_handle)) return skipStep(state, m_label, GONE);
    TerrainAsset next = value;
    m_resources->swapValue(m_handle, next);
}

namespace {

size_t heapBytes(const TerrainAsset& terrain) {
    size_t bytes = capacityBytes(terrain.heights) + capacityBytes(terrain.weights)
        + capacityBytes(terrain.foliage);
    for (const TerrainFoliage& layer : terrain.foliage) {
        bytes += capacityBytes(layer.parts) + capacityBytes(layer.density);
    }
    return bytes;
}

} // namespace

size_t TerrainEditCommand::bytes() const {
    return sizeof(*this) + heapBytes(m_before) + heapBytes(m_after);
}

void TerrainEditCommand::redo(Scene&, EditorState& state) {
    step(state, m_after);
}

void TerrainEditCommand::undo(Scene&, EditorState& state) {
    if (m_resources->isAlive(m_handle)) m_after = TerrainAsset(m_resources->get(m_handle));
    step(state, m_before);
}

bool TerrainEditCommand::tryMerge(Command& incoming) {
    auto* p = dynamic_cast<TerrainEditCommand*>(&incoming);
    // The asset already holds the incoming edit.
    return p && continues(p->m_handle, p->m_label);
}

void TerrainEditCommand::apply(
    ResourceManager& resources,
    CommandStack& history,
    TerrainHandle handle,
    const std::function<void(TerrainAsset&)>& edit,
    const char* label
) {
    const auto* open = dynamic_cast<const TerrainEditCommand*>(history.mergeTarget());
    std::unique_ptr<TerrainEditCommand> step;
    if (!open || !open->continues(handle, label)) {
        TerrainAsset before(resources.get(handle));
        step = std::make_unique<TerrainEditCommand>(resources, handle, std::move(before), label);
    }
    edit(resources.edit(handle));
    resources.commit(handle);
    if (step) history.push(std::move(step));
}

bool TerrainEditCommand::continues(TerrainHandle handle, const char* label) const {
    return handle == m_handle && std::strcmp(label, m_label) == 0;
}

namespace {

bool fits(
    const TerrainAsset& terrain,
    const GridRegion& region,
    const TerrainStrokeCommand::Patch& patch
) {
    const auto side  = static_cast<int>(terrain.resolution);
    const auto count = static_cast<size_t>(region.cells());
    return !region.empty() && region.i0 >= 0 && region.j0 >= 0 && region.i1 < side && region.j1 < side
        && terrain.hasValidGrid() && patch.heights.size() == count
        && patch.weights.size() == count * TerrainAsset::WEIGHTS_PER_VERTEX
        && patch.density.size() == terrain.foliage.size();
}

void putBack(TerrainAsset& terrain, const GridRegion& region, const TerrainStrokeCommand::Patch& patch) {
    const size_t width = static_cast<size_t>(region.i1 - region.i0 + 1);
    for (int j = region.j0; j <= region.j1; ++j) {
        const size_t from = static_cast<size_t>(j - region.j0) * width;
        const size_t to   = static_cast<size_t>(j) * terrain.resolution + region.i0;
        std::copy_n(patch.heights.begin() + from, width, terrain.heights.begin() + to);
        const size_t shares = TerrainAsset::WEIGHTS_PER_VERTEX;
        const auto   into   = terrain.weights.begin() + to * shares;
        std::copy_n(patch.weights.begin() + from * shares, width * shares, into);
        for (size_t f = 0; f < terrain.foliage.size(); ++f) {
            std::vector<uint8_t>& density = terrain.foliage[f].density;
            density.resize(terrain.heights.size(), 0);
            std::copy_n(patch.density[f].begin() + from, width, density.begin() + to);
        }
    }
}

size_t heapBytes(const TerrainStrokeCommand::Patch& patch) {
    size_t bytes = capacityBytes(patch.heights) + capacityBytes(patch.weights) + capacityBytes(patch.density);
    for (const std::vector<uint8_t>& layer : patch.density) bytes += capacityBytes(layer);
    return bytes;
}

} // namespace

TerrainStrokeCommand::Patch TerrainStrokeCommand::Patch::cut(
    const TerrainAsset& terrain,
    const GridRegion& region
) {
    Patch patch;
    patch.density.resize(terrain.foliage.size());
    for (int j = region.j0; j <= region.j1; ++j) {
        const size_t row   = static_cast<size_t>(j) * terrain.resolution;
        const size_t first = row + region.i0;
        const size_t last  = row + region.i1 + 1;
        const auto heights = terrain.heights.begin();
        patch.heights.insert(patch.heights.end(), heights + first, heights + last);
        patch.weights.insert(
            patch.weights.end(),
            terrain.weights.begin() + first * TerrainAsset::WEIGHTS_PER_VERTEX,
            terrain.weights.begin() + last * TerrainAsset::WEIGHTS_PER_VERTEX
        );
        // A stroke can add plants to a layer without a density map.
        for (size_t f = 0; f < terrain.foliage.size(); ++f) {
            const std::vector<uint8_t>& density = terrain.foliage[f].density;
            std::vector<uint8_t>& out = patch.density[f];
            if (density.size() != terrain.heights.size()) out.insert(out.end(), last - first, 0);
            else out.insert(out.end(), density.begin() + first, density.begin() + last);
        }
    }
    return patch;
}

void TerrainStrokeCommand::step(EditorState& state, Patch Stroke::*patch) {
    if (!m_resources->isAlive(m_handle)) return skipStep(state, m_label, GONE);
    const TerrainAsset& now = m_resources->get(m_handle);
    const bool fitting = std::all_of(m_strokes.begin(), m_strokes.end(), [&](const Stroke& stroke) {
        return fits(now, stroke.region, stroke.*patch);
    });
    if (!fitting) return skipStep(state, m_label, "its terrain's grid changed");
    std::vector<GridRegion> changed;
    for (const Stroke& stroke : m_strokes) {
        putBack(m_resources->edit(m_handle), stroke.region, stroke.*patch);
        changed.push_back(stroke.region);
    }
    m_resources->commit(m_handle, changed);
}

size_t TerrainStrokeCommand::bytes() const {
    size_t bytes = sizeof(*this) + capacityBytes(m_strokes);
    for (const Stroke& stroke : m_strokes) bytes += heapBytes(stroke.before) + heapBytes(stroke.after);
    return bytes;
}

void TerrainStrokeCommand::redo(Scene&, EditorState& state) {
    step(state, &Stroke::after);
}

void TerrainStrokeCommand::undo(Scene&, EditorState& state) {
    step(state, &Stroke::before);
}

template <typename HandleType>
void RenameAssetCommand<HandleType>::redo(Scene&, EditorState& state) {
    if (!m_resources->isAlive(m_handle)) return skipStep(state, m_label, GONE);
    m_resources->rename(m_handle, m_after);
}

template <typename HandleType>
void RenameAssetCommand<HandleType>::undo(Scene&, EditorState& state) {
    if (!m_resources->isAlive(m_handle)) return skipStep(state, m_label, GONE);
    m_resources->rename(m_handle, m_before);
}

template class RenameAssetCommand<MaterialHandle>;
template class RenameAssetCommand<TerrainHandle>;

} // namespace Vkm::Engine

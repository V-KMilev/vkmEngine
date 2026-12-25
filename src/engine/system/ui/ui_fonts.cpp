#include "system/ui/ui_fonts.h"

#include "debug/error/engine_error_log.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

void loadFonts(ResourceManager& resources, const std::vector<std::string>& fonts) {
    if (!loadAsset<FontAsset>(ENGINE_UI_FONT, Loader::engine(resources))) {
        reportError("Engine", ENGINE_UI_FONT, "the UI's font did not load: text naming no font draws none");
    }
    // All are removed first, so that a font which is no longer in the list is gone.
    std::vector<FontHandle> held;
    resources.forEachOfType<FontAsset>([&](FontHandle font, const FontAsset& asset) {
        if (!asset.isHidden()) held.push_back(font);
    });
    for (const FontHandle& font : held) resources.remove(font);
    for (const std::string& font : fonts) {
        if (loadAsset<FontAsset>(font, resources)) continue;
        reportError("Project", font, "the font did not load: its text draws none");
    }
}

FontHandle uiFont(const ResourceManager& resources, const std::string& name) {
    if (!name.empty()) return resources.findByName<FontAsset>(name);
    // The engine's folder stays the same while the program runs.
    static const std::string s_engineFont = engineAssetName(ENGINE_UI_FONT);
    return resources.findByName<FontAsset>(s_engineFont);
}

} // namespace Vkm::Engine

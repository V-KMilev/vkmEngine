#include "session/project/reload_watcher.h"

#include <string>
#include <system_error>

#include "core/clock.h"
#include "core/frame_context.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "session/asset/editor_cook.h"
#include "system/render/editor_render_hooks.h"
#include "system/script/module/script_module.h"

namespace Vkm::Engine {

ReloadWatcher::ReloadWatcher(const ScriptModule& scriptModule)
    : m_scriptModule(scriptModule)
{
}

void ReloadWatcher::update(EditorCoreContext& ec) {
    pollShaders(ec);

    // Watched even when it did not load, because its next build should be.
    const std::filesystem::path& module = m_scriptModule.modulePath();
    if (module.empty()) return;
    using Stamp = std::optional<std::filesystem::file_time_type>;
    std::error_code missing;
    const auto written = std::filesystem::last_write_time(stampOf(module), missing);
    const Stamp built  = missing ? Stamp() : Stamp(written);
    if (rebuilt(m_last, module, built)) ec.state.shell.changes.request(WorldChange::ReloadCode);
    if (m_last.module != module) m_last.module = module;
    m_last.built = built;
}

void ReloadWatcher::pollShaders(EditorCoreContext& ec) {
    m_shaderPollTimer += ec.frame.clock.deltaTime();
    if (m_shaderPollTimer < EditorCook::LOOK_INTERVAL) return;
    m_shaderPollTimer = 0.0f;

    const uint32_t reloaded = ec.hooks.reloadChangedShaders();
    if (reloaded > 0) ec.state.shell.toasts.push(
        ToastKind::Done,
        "Reloaded " + std::to_string(reloaded) + " shader(s)"
    );
}

} // namespace Vkm::Engine

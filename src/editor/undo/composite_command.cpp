#include "undo/composite_command.h"

#include <cstring>

namespace Vkm::Engine {

bool CompositeCommand::tryMerge(Command& incoming) {
    auto* p = dynamic_cast<CompositeCommand*>(&incoming);
    if (!p || std::strcmp(p->m_label, m_label) != 0) return false;
    // The steps of a gesture come in the same order in every frame, so the held step at the same place is asked first.
    for (size_t i = 0; i < p->m_commands.size(); ++i) {
        std::unique_ptr<Command>& step = p->m_commands[i];
        bool merged = i < m_commands.size() && m_commands[i]->tryMerge(*step);
        for (size_t h = 0; !merged && h < m_commands.size(); ++h) {
            merged = h != i && m_commands[h]->tryMerge(*step);
        }
        if (!merged) m_commands.push_back(std::move(step));
    }
    return true;
}

} // namespace Vkm::Engine

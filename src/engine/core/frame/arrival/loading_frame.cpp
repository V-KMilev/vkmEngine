#include "core/frame/arrival/loading_frame.h"

#include <cstdio>

namespace Vkm::Engine {

const char* stageWords(Arrival::Stage stage) {
    using Stage = Arrival::Stage;
    switch (stage) {
        case Stage::Expected: return "Loading the world";
        case Stage::Programs: return "Compiling shaders";
        case Stage::Assets:   return "Loading assets";
        case Stage::Lighting: return "Drawing and lighting the world";
        case Stage::Ready:    return "Ready";
    }
    return "";
}

void statusLine(const Arrival& arrival, char* line, size_t size) {
    const char* words = stageWords(arrival.stage);
    if (arrival.total > 0) std::snprintf(line, size, "%s %u / %u", words, arrival.done, arrival.total);
    else                   std::snprintf(line, size, "%s", words);
}

} // namespace Vkm::Engine

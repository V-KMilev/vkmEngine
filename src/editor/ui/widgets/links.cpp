#include "ui/widgets/links.h"

#include <string>
#include <thread>

#include <imgui.h>

namespace Vkm::Engine {

void openLinksAside() {
#if !defined(_WIN32)
    // ImGui's own way waits for the program that opens the address. On some desktops that ends only with the browser.
    static const auto s_open = ImGui::GetPlatformIO().Platform_OpenInShellFn;
    ImGui::GetPlatformIO().Platform_OpenInShellFn = [](ImGuiContext*, const char* address) {
        std::thread([address = std::string(address)] { s_open(nullptr, address.c_str()); }).detach();
        return true;
    };
#endif
}

} // namespace Vkm::Engine

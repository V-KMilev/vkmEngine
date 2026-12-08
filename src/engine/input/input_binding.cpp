#include "input/input_binding.h"

#include <string>

namespace Vkm::Engine {

std::string bindingName(const InputBinding& binding) {
    return std::visit([](auto control) { return std::string(Platform::name(control)); }, binding.control);
}

std::optional<InputBinding> bindingNamed(std::string_view name) {
    if (const auto button = Platform::buttonNamed(name)) return InputBinding::mouse(*button);
    if (const auto key = Platform::keyNamed(name)) return InputBinding::key(*key);
    return std::nullopt;
}

} // namespace Vkm::Engine

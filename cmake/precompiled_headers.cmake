# vkm_precompile_headers(<target> [<header>...])
#
# Precompiles the standard and glm headers that most of the engine's files include, and each <header> given, so the files of <target> do not parse them one by one. A file still includes what it names (docs/tools/building.md, "What a change rebuilds").
function(vkm_precompile_headers target)
    target_precompile_headers(${target} PRIVATE
        <algorithm>
        <array>
        <chrono>
        <cmath>
        <cstddef>
        <cstdint>
        <cstdio>
        <cstdlib>
        <filesystem>
        <functional>
        <iomanip>
        <limits>
        <map>
        <memory>
        <mutex>
        <optional>
        <sstream>
        <string>
        <string_view>
        <tuple>
        <type_traits>
        <unordered_map>
        <utility>
        <vector>
        <glm/glm.hpp>
        <glm/gtc/constants.hpp>
        <glm/gtc/epsilon.hpp>
        <glm/gtc/matrix_transform.hpp>
        <glm/gtc/quaternion.hpp>
        ${ARGN}
    )
endfunction()

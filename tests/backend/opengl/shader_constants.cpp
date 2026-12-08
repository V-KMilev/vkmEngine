// The engine's constants put before every shader stage, as GLSL states them.

#include <cmath>
#include <cstdio>
#include <regex>
#include <string>

#include "gl_shader_constants.h"

#include "harness/check.h"

using namespace Vkm::Engine;

TEST("every float the shaders' constants state is written to the nine digits a float needs to read back as itself") {
    // A whole number is exact however few its digits; any other value needs nine significant ones.
    const std::string prelude = shaderConstants();
    const std::regex  literal(R"((?:const (?:float|vec\d)\s+\w+\s*=|vec\d\(|,)\s*(-?[0-9]+\.[0-9]+(?:e[-+]?[0-9]+)?))");
    int read = 0;
    int cut  = 0;
    for (std::sregex_iterator it(prelude.begin(), prelude.end(), literal), end; it != end; ++it) {
        const std::string number = (*it)[1];
        const double value = std::stod(number);
        ++read;
        if (value == std::floor(value)) continue;
        std::string digits;
        for (const char c : number.substr(0, number.find('e'))) {
            if (c >= '0' && c <= '9' && !(digits.empty() && c == '0')) digits += c;
        }
        if (digits.size() < 9) {
            std::printf("  cut short: %s\n", number.c_str());
            ++cut;
        }
    }
    CHECK(read > 20);
    CHECK(cut == 0);
}

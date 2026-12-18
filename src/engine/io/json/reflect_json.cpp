#include "io/json/reflect_json.h"

#include <cstddef>

#include "io/json/json_number.h"
#include "io/json/json_vec.h"

namespace Vkm::Engine::ReflectJson {

nlohmann::json leafToJson(bool v) { return v; }
nlohmann::json leafToJson(int v) { return v; }
nlohmann::json leafToJson(uint16_t v) { return v; }
nlohmann::json leafToJson(uint32_t v) { return v; }
nlohmann::json leafToJson(float v) { return v; }
nlohmann::json leafToJson(const std::string& s) { return s; }
nlohmann::json leafToJson(const glm::vec2& v) { return vec2ToJson(v); }
nlohmann::json leafToJson(const glm::vec3& v) { return vec3ToJson(v); }
nlohmann::json leafToJson(const glm::vec4& v) { return vec4ToJson(v); }
nlohmann::json leafToJson(const glm::quat& q) { return quatToJson(q); }

nlohmann::json leafToJson(const glm::mat4& m) {
    nlohmann::json out = nlohmann::json::array();
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) out.push_back(m[c][r]);
    }
    return out;
}

void leafFromJson(const nlohmann::json& j, bool& v) { v = j.get<bool>(); }
void leafFromJson(const nlohmann::json& j, int& v) { v = jsonToNumber<int>(j); }
void leafFromJson(const nlohmann::json& j, uint16_t& v) { v = jsonToNumber<uint16_t>(j); }
void leafFromJson(const nlohmann::json& j, uint32_t& v) { v = jsonToNumber<uint32_t>(j); }
void leafFromJson(const nlohmann::json& j, float& v) { v = jsonToNumber<float>(j); }
void leafFromJson(const nlohmann::json& j, std::string& s) { s = j.get<std::string>(); }
void leafFromJson(const nlohmann::json& j, glm::vec2& v) { v = jsonToVec<2>(j); }
void leafFromJson(const nlohmann::json& j, glm::vec3& v) { v = jsonToVec<3>(j); }
void leafFromJson(const nlohmann::json& j, glm::vec4& v) { v = jsonToVec<4>(j); }
void leafFromJson(const nlohmann::json& j, glm::quat& q) { q = jsonToQuat(j); }

void leafFromJson(const nlohmann::json& j, glm::mat4& m) {
    const nlohmann::json::array_t& values = j.get_ref<const nlohmann::json::array_t&>();
    if (values.size() != 16) {
        throw nlohmann::json::type_error::create(302, "expected an array of 16 numbers", &j);
    }
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            m[c][r] = jsonToNumber<float>(values[static_cast<size_t>(c * 4 + r)]);
        }
    }
}

} // namespace Vkm::Engine::ReflectJson

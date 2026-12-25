#include "base/container/type_id.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

namespace Vkm::Engine::Detail {

namespace {

bool isDigit(char c) {
    return c >= '0' && c <= '9';
}

// An identifier is written as its decimal length and then its letters.
size_t skipSourceName(const std::string& name, size_t at) {
    size_t length = 0;
    while (at < name.size() && isDigit(name[at])) {
        length = length * 10 + static_cast<size_t>(name[at++] - '0');
    }
    return at + length;
}

// Whether the entity named just after a Z or an N has internal linkage: an L stands before its identifier, after nothing but cv-qualifiers, namespaces and substitutions.
bool opensOnInternalName(const std::string& name, size_t at) {
    while (at < name.size() && (name[at] == 'r' || name[at] == 'V' || name[at] == 'K')) ++at;
    while (at < name.size()) {
        if (isDigit(name[at])) {
            at = skipSourceName(name, at);
        } else if (name[at] == 'S' && at + 1 < name.size() && name[at + 1] == 't') {
            at += 2;
        } else if (name[at] == 'S') {
            const size_t end = name.find('_', at);
            if (end == std::string::npos) return false;
            at = end + 1;
        } else {
            break;
        }
    }
    return at + 1 < name.size() && name[at] == 'L' && isDigit(name[at + 1]);
}

// Whether two translation units can each have a type of this name: one in an anonymous namespace, one nested in an entity with internal linkage, or Clang's unnamed `$_0`. MSVC's names do not mark internal linkage.
bool isTranslationUnitLocal(const std::string& name) {
    if (name.find("_GLOBAL__N") != std::string::npos
        || name.find("anonymous namespace") != std::string::npos
        || name.find('$') != std::string::npos) {
        return true;
    }

    for (size_t at = 0; at < name.size();) {
        const char c = name[at];
        if (isDigit(c)) {
            at = skipSourceName(name, at);
        } else if (c == 'Z' || c == 'N') {
            if (opensOnInternalName(name, at + 1)) return true;
            ++at;
        } else if (c == 'L' && at + 1 < name.size() && name[at + 1] != '_') {
            // A literal: its type, and then a value, whose digits are no length.
            at = isDigit(name[at + 1]) ? skipSourceName(name, at + 1) : at + 2;
            while (at < name.size() && name[at] != 'E') ++at;
        } else if ((c == 'S' || c == 'T' || c == 'A' || c == '_')
            && at + 1 < name.size() && isDigit(name[at + 1])) {
            // A substitution, a template parameter, an array bound or a discriminator. Its digits are no length.
            ++at;
            while (at < name.size() && isDigit(name[at])) ++at;
        } else {
            ++at;
        }
    }
    return false;
}

} // namespace

TypeId typeIdFromInfo(const std::type_info& info) {
    static std::mutex s_mutex;
    static std::unordered_map<std::string, TypeId> s_ids;
    static TypeId s_next = 0;

    // A copy of the name and not &info, because a hot reload unloads the module that holds the type_info. A name local to one translation unit is not unique, so the address is added to it.
    std::string key = info.name();
    if (isTranslationUnitLocal(key)) {
        key += '@';
        key += std::to_string(reinterpret_cast<std::uintptr_t>(&info));
    }

    std::lock_guard<std::mutex> lock(s_mutex);
    auto [it, inserted] = s_ids.try_emplace(std::move(key), s_next);
    if (inserted) ++s_next;
    return it->second;
}

} // namespace Vkm::Engine::Detail

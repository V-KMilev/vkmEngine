#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "vkm_log/logger.h"

#include "base/reflect/enum_names.h"
#include "base/reflect/reflect.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

struct AgentCall;

/**
 * @brief The tools of an agent that concern the project and not one scene (agentTools).
 *
 * Each throws an AgentRefusal when it cannot do what was asked.
 */
namespace ProjectTools {

/// What can be put into a scene: the kinds of assets, and prefabs.
#define VKM_LISTED_KIND(tag, type, name, cooked) tag,
enum class Listed : uint8_t {
    VKM_ASSET_KINDS(VKM_LISTED_KIND)
    Prefab,
    Count
};
#undef VKM_LISTED_KIND

struct ProjectArguments {};

struct ManualArguments {
    std::optional<std::string> page;
    std::optional<std::string> section;
    std::optional<std::string> search;
};

struct AssetsArguments {
    std::optional<Listed>      kind;
    std::optional<std::string> name;
};

struct LogArguments {
    std::optional<Log::Level> level;
};

/// Where things stand.
std::string project(AgentCall& call, const ProjectArguments& given);

/// A page of the manual, a section of one, or what a search finds in it.
std::string manual(const ManualArguments& given);

/// The names of the project's assets and prefabs.
std::string assets(AgentCall& call, const AssetsArguments& given);

/**
 * @brief The lines of the log since the last call.
 *
 * Of too many, the oldest are left out, and the answer says how many.
 */
std::string log(AgentCall& call, const LogArguments& given);

} // namespace ProjectTools

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Log::Level, "Debug", "Info", "Warning", "Error", "Fatal")

#define VKM_LISTED_NAME(tag, type, name, cooked) name,
VKM_ENUM_NAMES(::Vkm::Engine::ProjectTools::Listed, VKM_ASSET_KINDS(VKM_LISTED_NAME) "prefab")
#undef VKM_LISTED_NAME

VKM_REFLECT_BEGIN(::Vkm::Engine::ProjectTools::ProjectArguments)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::ProjectTools::ManualArguments)
    VKM_F(page, "A page by its path, such as 'physics' or 'recipes/add-a-character'. A long page gives its beginning and the list of its sections.")
    VKM_F(section, "The heading of one section of that page, such as 'Rigidbody'")
    VKM_F(search, "Words to look for in every page. The answer names the sections that have all of them.")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::ProjectTools::AssetsArguments)
    VKM_F(kind, "Only this kind")
    VKM_F(name, "Only names with this text in them, in any case")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::ProjectTools::LogArguments)
    VKM_F(level, "The least important lines to give. Info when left out.")
VKM_REFLECT_END()

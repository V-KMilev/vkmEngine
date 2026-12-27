#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "base/named_value.h"
#include "base/reflect/reflect.h"
#include "io/project/tick_rate.h"
#include "input/input_binding.h"
#include "io/project/render_settings.h"

namespace Vkm::Engine {

namespace Config {

    constexpr uint32_t MAX_PLAYERS_PER_GAME = 64;

    /**
     * @brief The seats that a project gets for the number it asked for.
     *
     * @param seats 0 stays 0, and the session then refuses to host.
     * @return Clamped to [0, MAX_PLAYERS_PER_GAME].
     */
    constexpr uint32_t clampSeats(uint32_t seats) {
        return seats > MAX_PLAYERS_PER_GAME ? MAX_PLAYERS_PER_GAME : seats;
    }

    constexpr float MAX_LAG = 5.0f;  ///< In seconds. A connection that is silent for longer is given up.

    constexpr uint32_t DEFAULT_VOICE_LIMIT = 128;  ///< The sounds that play at once where the project names no limit: the audio device's own (Audio::DEFAULT_VOICE_LIMIT).

} // namespace Config

/**
 * @brief A logo that a project shows at startup.
 *
 * `seconds` does not count the fades.
 */
struct SplashEntry {
    std::string image;
    float       seconds = 1.5f;
};

/**
 * @brief The picture that one scene shows while it loads.
 *
 * It is an entry of LoadingScreen::scenes.
 */
struct ScenePicture {
    std::string scene;
    std::string picture;
};

/**
 * @brief A game's own loading screen: a picture that fills the screen while a scene loads, the engine's steps over its foot.
 *
 * With none, the engine's own screen shows.
 */
struct LoadingScreen {
    std::string               picture;
    std::vector<ScenePicture> scenes;

    /**
     * @brief The picture shown while @p scene loads: its own, else `picture`.
     *
     * @param scene A path from the project's root. Empty, for a world built in code, names none of its own.
     * @return Empty for the engine's own screen.
     */
    const std::string& pictureFor(const std::string& scene) const;
};

/**
 * @brief What a project.json says about its game.
 */
struct Project {
    static constexpr const char* FILE = "project.json";  ///< The file that makes a directory a project.

    static constexpr uint32_t MAX_ICON_SIDE = 256;       ///< In pixels, the most that the icon of a Windows executable can have.

    std::string name;
    std::string playerFolder;
    std::string icon;
    std::string version;
    std::string engineVersion;
    std::string entryScene;
    uint32_t    tickRate = Config::DEFAULT_TICK_RATE;

    uint32_t    maxPlayers = 10;

    uint16_t    netPort = 27750;

    float       maxLag = 1.0f;

    uint32_t    voiceLimit = Config::DEFAULT_VOICE_LIMIT;

    std::vector<std::string> soundBuses;

    std::string defaultSoundBus;

    std::vector<SplashEntry> splash;

    std::vector<std::string> fonts;

    LoadingScreen loading;

    std::vector<InputAction> actions;  ///< With their default bindings, ordered by name.

    std::vector<NamedValue> choices;

    RenderSettings render;

    /// What the folder of the player's files is named after (Roots::playerRoot).
    const std::string& playerFolderOrName() const { return playerFolder.empty() ? name : playerFolder; }

    /**
     * @brief Whether saving @p other would write the same project.json.
     *
     * @param other The other project.
     * @return True when all fields are equal, also in the lists and the render settings.
     */
    bool operator==(const Project& other) const;
    bool operator!=(const Project& other) const { return !(*this == other); }
};

/**
 * @brief Read the project.json in @p projectRoot.
 *
 * It warns of a field that does not read, which keeps its default, and of a key that this struct does not know.
 *
 * @param projectRoot The directory of project.json.
 * @return The project, named after its folder when the file gives no name. None, after logging why, when there is no project.json or it does not parse.
 */
std::optional<Project> loadProject(const std::filesystem::path& projectRoot);

/// What a project.json that names every setting of @p project holds.
nlohmann::json projectToJson(const Project& project);

/**
 * @brief The project that a project.json with @p doc in it gives.
 *
 * It is as loadProject() reads it, but without the warnings, and a missing name stays missing.
 *
 * @param doc What projectToJson() wrote, or a part of it. A setting that is missing or does not read has its default.
 */
Project projectFromJson(const nlohmann::json& doc);

/**
 * @brief Write @p project to the project.json in @p projectRoot.
 *
 * Only what differs from what the file reads as is changed. A field back at its default is taken out, and an edited list or action is written whole.
 *
 * All else stays as written, also a key that this struct does not know and a value that does not read.
 *
 * @param projectRoot Created when it is missing.
 * @param project     The project to write.
 * @return True when the file was written. A project.json that does not parse is not replaced.
 */
[[nodiscard]] bool saveProject(const std::filesystem::path& projectRoot, const Project& project);

/**
 * @brief Write this engine's version into the project.json in @p projectRoot.
 *
 * The rest of the file stays as written, so a setting that does not read is still there to mend.
 *
 * @param projectRoot The directory of project.json.
 * @param name        A new name for the project, which is another game then: its playerFolder goes. Empty keeps the one it has.
 * @return True when the file was written. A project.json that does not parse is not replaced.
 */
[[nodiscard]] bool updateProject(const std::filesystem::path& projectRoot, const std::string& name = {});

/// Whether @p directory contains a project.json.
bool isProjectRoot(const std::filesystem::path& directory);

/**
 * @brief Whether a project made for @p engineVersion opens and builds with this engine.
 *
 * @param engineVersion A project's engineVersion.
 * @return True when the major and minor version are this engine's, or when the string is empty.
 */
bool compatibleEngine(const std::string& engineVersion);

/**
 * @brief Find the project that a path belongs to.
 *
 * @param start A directory or a file.
 * @return The root, absolute and normalized. Empty when there is no project.json at @p start or above it, and when @p start is empty or does not exist.
 */
std::filesystem::path findProjectRoot(const std::filesystem::path& start);

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::ScenePicture)
    VKM_F(scene, "The scene, by its path from the project's root")
    VKM_F(picture, "The picture shown while it loads, by its path from the project's root; none shows the engine's own screen")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::LoadingScreen)
    VKM_F(picture, "The picture shown while a scene loads, by its path from the project's root; none shows the engine's own screen")
    VKM_F(scenes, "The scenes that show a picture of their own while they load, in place of `picture`")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::SplashEntry)
    VKM_F(image, "The image to show, by its path from the project's root")
    VKM_F(seconds, 0.1f, 10.0f, "Seconds it stays at full opacity; the fades add to it")
VKM_REFLECT_END()

// `actions` has a format of its own (actions_json.h).
VKM_REFLECT_BEGIN(::Vkm::Engine::Project)
    VKM_F(name, "Titles the window and names the project everywhere, the folder of the player's files too while playerFolder is empty")
    VKM_F(playerFolder, "The folder of the player's saves, settings and logs, on their computer; none takes the game's name. Before you rename a game that players have, write its old name here. Give no two games the same one")
    VKM_F(icon, "The game's icon, its window's and its executable's: a small square PNG in the project; none wears the engine's")
    VKM_F(version, "The game's own version: it names the packages, and a server takes only players who have the same")
    VKM_F(engineVersion, "The engine release it is made for; `vkm update` moves it to this one")
    VKM_F(entryScene, "The scene the runtime and the server boot, relative to the project root")
    VKM_F(tickRate, Config::MIN_TICK_RATE, Config::MAX_TICK_RATE, "Simulation ticks a second, at both ends")
    VKM_F(maxPlayers, 0.0f, Config::MAX_PLAYERS_PER_GAME, "Seats this game has; one more is refused")
    VKM_F(netPort, 1024.0f, 65535.0f, "Where the game is served unless a run passes --port")
    VKM_F(maxLag, 0.0f, Config::MAX_LAG, "The longest round trip, in seconds, that is made up for: past it a client's movement is no longer corrected and a shot is judged late")
    VKM_F(voiceLimit, "Sounds that play at once: past it the weakest gives way, and each one more costs mixing time")
    VKM_F(soundBuses, "The game's sound buses by name, such as Music. Each is a volume the player sets under the master, for the sounds that name it. The volume is kept by the name. When one goes or takes another name while a game plays, a sound already playing may follow the wrong volume until it starts again")
    VKM_F(defaultSoundBus, "The bus in soundBuses for a sound that names none. Empty plays such a sound under the master alone")
    VKM_F(splash, "Logos shown after the engine's own, in order")
    VKM_F(fonts, "The game's own font files, by their path from the project's root, as a UI Text names them")
    VKM_F(loading, "The game's own loading screen, by scene")
    VKM_F(choices, "The game's own choices for the player, such as its crosshair, each with its value until the player picks one. A UISetting with Game shows and sets one, and a behavior reads it with choice()")
    VKM_F(render, "What the game looks like, as its author left it")
VKM_REFLECT_END()

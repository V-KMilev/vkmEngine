// What a client opens because a server names it.

#include <string>

#include "net/wire/project_path.h"

#include "harness/check.h"

using namespace Vkm::Engine;

TEST("a path a server names opens a JSON file inside the project, and nothing else") {
    CHECK(isProjectJsonPath("prefabs/chest.json"));
    CHECK(isProjectJsonPath("scenes/second floor.json"));
    CHECK(isProjectJsonPath("prefabs/console.json"));
    CHECK(isProjectJsonPath("prefabs/com10.json"));

    CHECK(!isProjectJsonPath(""));
    CHECK(!isProjectJsonPath(".json"));
    CHECK(!isProjectJsonPath("prefabs/chest.txt"));
    CHECK(!isProjectJsonPath("../outside.json"));
    CHECK(!isProjectJsonPath("prefabs/../../outside.json"));
    CHECK(!isProjectJsonPath("/etc/chest.json"));
    CHECK(!isProjectJsonPath("C:/chest.json"));
    CHECK(!isProjectJsonPath("\\\\host\\share\\chest.json"));
    CHECK(!isProjectJsonPath("prefabs/chest\x01.json"));
    CHECK(!isProjectJsonPath(std::string(NET_PROJECT_PATH_MAX, 'p') + ".json"));
}

TEST("a path naming a Windows device is refused in any case, folder or spelling Windows reads as one") {
    CHECK(!isProjectJsonPath("con.json"));
    CHECK(!isProjectJsonPath("prefabs/CON.json"));
    CHECK(!isProjectJsonPath("prefabs/nul.scene.json"));
    CHECK(!isProjectJsonPath("aux/chest.json"));
    CHECK(!isProjectJsonPath("prefabs/lpt1.json"));
    CHECK(!isProjectJsonPath("prefabs/Com9.json"));
    CHECK(!isProjectJsonPath("prefabs/con .json"));
    CHECK(!isProjectJsonPath("prefabs/prn   .json"));
    CHECK(!isProjectJsonPath("con /chest.json"));
    CHECK(!isProjectJsonPath("prefabs/com\xC2\xB9.json"));
    CHECK(!isProjectJsonPath("prefabs/LPT\xC2\xB3.json"));
}

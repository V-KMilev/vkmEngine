// A game that quits in the editor's Play.

#include <string>

#include "core/frame_context.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

namespace EditorGameQuit {

class Leaver : public Vkm::Engine::Behavior<Leaver> {
    public:
        void onFixedUpdate(float) override {
            if (++ticks == 1) quit();
        }

    public:
        static inline int ticks = 0;
};

} // namespace EditorGameQuit

VKM_BEHAVIOR(::EditorGameQuit::Leaver)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using EditorGameQuit::Leaver;

TEST("a game's quit in Play stops the session and the editor runs on, its scene as Play found it") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();

    std::string authored;
    int frames = 0;
    // The session plays paused, one tick a frame. The game quits on its first tick, and the editor stops the session in the next frame.
    game.run(5, [&](int frame) {
        frames = frame;
        Desk& desk = editor.desk();
        if (frame != 1) return;
        WorldChanges::answerGame(desk.ec.frame, desk.state, desk.play);
        addBehavior<Leaver>(desk.scene(), desk.scene().createEntity());
        authored = desk.sceneText();
        desk.startPlay();
    });

    Desk& desk = editor.desk();
    CHECK(frames == 5);
    CHECK(Leaver::ticks >= 1);
    CHECK(!desk.play.isPlaying());
    CHECK(changes(authored, desk.sceneText()) == "");
}

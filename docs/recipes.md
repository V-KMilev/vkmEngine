# Recipes

Short answers to "how do I". Each page does one task, step by step, and links to the page that explains it. The first part is for someone who makes a game, and the second for someone who changes the engine.

## Making a game

| To | Read |
|---|---|
| Make the ground of an outdoor level | [Make a terrain](recipes/make-a-terrain.md) |
| Light a level, outdoors and indoors | [Light a scene](recipes/light-a-scene.md) |
| Give a level its weather, and change it while the game runs | [Weather](weather.md#changing-it) |
| Bring in a person who walks and runs | [Add a character](recipes/add-a-character.md) |
| Let several people play together | [Make it multiplayer](recipes/make-it-multiplayer.md) |
| Use a library that somebody else wrote, such as one for voice chat | [Bring a library](recipes/bring-a-library.md) |
| Give the game to players | [Ship a game](recipes/ship-a-game.md) |
| Find out why the game does what you did not mean, or crashes | [When something goes wrong](recipes/when-something-goes-wrong.md) |

The rest are a few lines of code each, grouped by what they are about:

- **[Moving and acting](recipes/moving-and-acting.md):** [move and jump](recipes/moving-and-acting.md#move-a-character-and-jump), [a camera that follows](recipes/moving-and-acting.md#follow-it-with-the-camera), [put it somewhere else](recipes/moving-and-acting.md#put-it-somewhere-else), [aim at the cursor](recipes/moving-and-acting.md#aim-at-the-cursor), [shoot](recipes/moving-and-acting.md#shoot-or-see-whether-something-is-in-the-way), [make a prefab appear](recipes/moving-and-acting.md#make-a-prefab-appear), [do it later, or a cooldown](recipes/moving-and-acting.md#do-it-later-or-wait-between-two), [choose at random](script/using.md#random-numbers)
- **[Touching and finding](recipes/touching-and-finding.md):** [react to a hit](recipes/touching-and-finding.md#react-to-a-hit), [pick something up](recipes/touching-and-finding.md#pick-something-up), [an explosion](recipes/touching-and-finding.md#push-what-is-near-an-explosion), [find one thing](recipes/touching-and-finding.md#find-one-thing-by-its-behavior-or-its-name), [the nearest of a kind](recipes/touching-and-finding.md#find-the-nearest-of-a-kind)
- **[Sound and animation](recipes/sound-and-animation.md):** [a sound](recipes/sound-and-animation.md#play-a-sound), [music](recipes/sound-and-animation.md#play-sounds-and-music-that-go-on), [an animation](recipes/sound-and-animation.md#play-an-animation), [stand, walk and run](recipes/sound-and-animation.md#stand-walk-and-run), [hold something](recipes/sound-and-animation.md#hold-something-while-it-moves), [footsteps](recipes/sound-and-animation.md#hear-a-footstep)
- **[Screens](recipes/screens.md):** [a score](recipes/screens.md#show-a-score), [buttons and sliders](recipes/screens.md#make-a-button-a-slider-a-toggle-or-a-choice), [a pause menu](recipes/screens.md#make-a-pause-menu), [a label over something](recipes/screens.md#put-a-label-over-something-in-the-world), [the next level, again, or quit](recipes/screens.md#go-to-the-next-level-start-again-or-leave)
- **[Saves and settings](recipes/saves-and-settings.md):** [save progress](recipes/saves-and-settings.md#save-a-players-progress), [change a key](recipes/saves-and-settings.md#show-a-key-and-let-the-player-change-it), [choose the graphics](recipes/saves-and-settings.md#let-the-player-choose-the-graphics), [the volume](recipes/saves-and-settings.md#let-the-player-choose-the-volume), [the mouse and the field of view](recipes/saves-and-settings.md#let-the-player-choose-the-mouse-and-the-field-of-view), [a choice of the game's own](recipes/add-a-game-choice.md)
- **[Events and the network](recipes/events-and-network.md):** [tell the rest of the game](recipes/events-and-network.md#tell-the-rest-of-the-game), [share a value with every player](recipes/events-and-network.md#share-a-value-with-every-player), [a value the player changes at once](recipes/events-and-network.md#share-a-value-that-the-player-changes-at-once), [an effect for every player](recipes/events-and-network.md#play-an-effect-for-every-player)

### Before you copy

The code goes into a behavior's `.cpp` file, which begins with `using namespace Vkm::Engine;`. In a header, write `Engine::` before the engine's names ([Where your types live](script/using.md#where-your-types-live)). A call without a name before it, such as `playSound`, is a function that every behavior has ([Behavior](script/using.md#behavior)). Names such as `aimAt`, `damage` or `Health` stand for your own code ([Where a value lives](script/using.md#where-a-value-lives)).

A file includes the header of each component it names, and the [reference](reference/components.md) gives each one's line. Of the rest, `UI::` is in `ecs/ui_build.h`, `Math::` in a header of its own for each subject under `base/math/`, what `resources()` gives in `resource/resource_manager.h`, `readOwnFile` in `io/json/own_file.h`, `NetSchema` in `net/wire/schema.h` and `CountWatch` in `net/replication/count_watch.h`.

The answers are for a game played alone. In one for several players, ask `isSimulated()` before you move something, and `isAuthority()` before you decide something ([The five questions](net/using.md#the-five-questions)).

**A level played alone waits for the player.** Its behaviors start behind the splash or the loading screen, and it plays on from the moment that the screen begins to lift. An online one is the server's and does not wait, so there a clock that the player sees counts by `playTime()` ([Time and pause](script/using.md#time-and-pause)).

## Working on the engine

| To add | Read | When |
|---|---|---|
| a component | [Add a component to the engine](recipes/add-a-component.md) | An entity should say something new about itself, in any game |
| a system | [Add a system](recipes/add-a-system.md) | Something must happen for the whole world in every tick or frame |
| a render pass | [Add a render pass](recipes/add-a-render-pass.md) | An effect needs a drawing step of its own |
| a job | [Add a job](recipes/add-a-job.md) | Some work is too long for one frame |
| an asset kind | [Add an asset kind](recipes/add-an-asset-kind.md) | The engine should load a kind of file that it does not know |
| a render setting | [Add a render setting](recipes/add-a-setting.md) | A project or a player should choose something about the picture |
| a test | [Add a test](recipes/add-a-test.md) | You changed anything |

A change is rarely one file. Before you start, find the closest thing that exists and make yours look like it. Before you finish, ask five questions. Does something that systems pass to one another change? Must a save keep it? Can the editor change it? Must the cook make it? Which page now says something that is not true?

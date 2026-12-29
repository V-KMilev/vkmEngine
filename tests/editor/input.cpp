// Who has the pointer and the keyboard (InputOwnership).

#include "input/input_ownership.h"

#include <string>
#include <vector>

#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

using S = InputSignals;

InputOwnership ownerWith(const std::vector<bool InputSignals::*>& reported) {
    InputSignals signals;
    for (bool InputSignals::* const signal : reported) signals.*signal = true;
    return resolveInputOwnership(signals);
}

// The questions that it answers with yes.
std::string answers(const InputOwnership& owner) {
    std::string yes;
    if (owner.gameHasKeyboard())      yes += " gameHasKeyboard";
    if (owner.hostOwnsKeyboard())     yes += " hostOwnsKeyboard";
    if (owner.editorHasKeys())        yes += " editorHasKeys";
    if (owner.editorHasSessionKeys()) yes += " editorHasSessionKeys";
    if (owner.hostOwnsPointer())      yes += " hostOwnsPointer";
    if (owner.clickPicks())           yes += " clickPicks";
    return yes;
}

} // namespace

TEST("a key and a click go to the game, to the editor or to the field, menu or drag that holds them") {
    struct Case {
        std::string                       when;
        std::vector<bool InputSignals::*> reported;
        PointerOwner                      pointer;
        std::string                       yes;
    };
    const std::vector<Case> cases = {
        {"while editing", {&S::viewportHovered}, PointerOwner::Scene, " editorHasKeys editorHasSessionKeys hostOwnsPointer clickPicks"},
        {"over the game's UI", {&S::viewportHovered, &S::gameUIHovered}, PointerOwner::GameUI, " editorHasKeys editorHasSessionKeys hostOwnsPointer clickPicks"},
        {"in a terrain stroke", {&S::viewportHovered, &S::stroking}, PointerOwner::Scene, " hostOwnsPointer clickPicks"},
        {"in a gizmo drag that left the view", {&S::gizmoDragging}, PointerOwner::GizmoHandle, " hostOwnsPointer"},
        {"at a popup", {&S::viewportHovered, &S::popupOpen}, PointerOwner::Scene, " hostOwnsKeyboard hostOwnsPointer clickPicks"},
        {"in a rebind", {&S::viewportHovered, &S::rebinding}, PointerOwner::Scene, " hostOwnsKeyboard hostOwnsPointer clickPicks"},
        {"in a session", {&S::playing, &S::viewportHovered}, PointerOwner::Scene, " gameHasKeyboard editorHasSessionKeys"},
        {"in a session, over the game's UI", {&S::playing, &S::viewportHovered, &S::gameUIHovered}, PointerOwner::GameUI, " gameHasKeyboard editorHasSessionKeys"},
        {"in a session, over an overlay", {&S::playing, &S::viewportHovered, &S::overlayHovered}, PointerOwner::Overlay, " gameHasKeyboard editorHasSessionKeys hostOwnsPointer"},
        {"in a session, over a panel", {&S::playing}, PointerOwner::Panel, " hostOwnsKeyboard editorHasKeys editorHasSessionKeys hostOwnsPointer"},
        {"in a session, in a text field", {&S::playing, &S::viewportHovered, &S::typing}, PointerOwner::Scene, " gameHasKeyboard hostOwnsKeyboard"},
        {"in a session that grabbed the cursor", {&S::playing, &S::cursorCaptured}, PointerOwner::Captured, " gameHasKeyboard editorHasSessionKeys"},
        {"in an ejected session", {&S::playing, &S::ejected, &S::viewportHovered}, PointerOwner::Scene, " hostOwnsKeyboard editorHasKeys editorHasSessionKeys hostOwnsPointer clickPicks"}
    };
    for (const Case& row : cases) {
        const InputOwnership owner = ownerWith(row.reported);
        CHECK(row.when + answers(owner) == row.when + row.yes);
        CHECK(owner.pointer == row.pointer);
    }

    // While the cursor is grabbed, ImGui reports nothing hovered. The cursor comes back where it was grabbed.
    const InputOwnership grabbed = ownerWith({&S::playing, &S::viewportHovered, &S::cursorCaptured});
    CHECK(!grabbed.gizmoMayHover());
    CHECK(!grabbed.navigationMayHover());
    CHECK(nextViewportHover(true, false, grabbed));
    CHECK(!nextViewportHover(true, false, ownerWith({&S::playing, &S::viewportHovered})));

    // The Console's list answers Copy itself, and a preview the keys that frame a view.
    const InputOwnership console = ownerWith({&S::consoleKeys});
    CHECK(console.editorHasKeys());
    CHECK(!console.copiesEntities());
    CHECK(console.framesScene());
    const InputOwnership preview = ownerWith({&S::previewHovered});
    CHECK(preview.copiesEntities());
    CHECK(!preview.framesScene());
}

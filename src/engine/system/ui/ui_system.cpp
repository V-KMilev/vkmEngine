#include "system/ui/ui_system.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>

#include <glm/gtc/constants.hpp>

#include "base/event/event_bus.h"
#include "base/profiler.h"
#include "core/clock.h"
#include "core/cursor_asks.h"
#include "core/host_chrome.h"
#include "core/input_map.h"
#include "core/player_settings.h"
#include "core/frame/hidden_set.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/ui_events.h"
#include "ecs/scene.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_choice.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_key_binding.h"
#include "ecs/component/ui/ui_scroll.h"
#include "ecs/component/ui/ui_slider.h"
#include "ecs/component/ui/ui_stack.h"
#include "ecs/component/ui/ui_tab.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/component/ui/ui_text_field.h"
#include "ecs/component/ui/ui_toggle.h"
#include "net/net_session.h"
#include "system/ui/ui_hints.h"
#include "system/ui/ui_settings.h"
#include "system/ui/ui_text_fields.h"
#include "vkm_platform/window/window.h"

namespace Vkm::Engine {

namespace {

// A toggle that is on, or a tab whose page shows, rests in its own color.
const glm::vec4& tintOf(const Scene& scene, EntityId entity, const UIButton& button) {
    const bool resting     = button.state == UIButton::State::Normal;
    const UIToggle* toggle = scene.tryGet<UIToggle>(entity);
    if (resting && toggle && toggle->on && toggle->onColor.w > 0.0f) return toggle->onColor;
    const UITab* tab  = scene.tryGet<UITab>(entity);
    const bool chosen = tab && tab->page && !scene.has<Hidden>(tab->page);
    if (resting && chosen && tab->onColor.w > 0.0f) return tab->onColor;
    return button.colorForState();
}

// The tabs beside @p tab are those under its parent: their pages hide, then its own shows, even one they share.
void chooseTab(Scene& scene, EntityId tab, const UITab& chosen) {
    HierarchyOperations::forEachChild(scene, HierarchyOperations::parentOf(scene, tab), [&](EntityId beside) {
        const UITab* other = scene.tryGet<UITab>(beside);
        if (other && beside != tab) setHidden(scene, other->page, true);
    });
    setHidden(scene, chosen.page, false);
}

EntityId firstChildOf(const Scene& scene, EntityId parent) {
    const Hierarchy* node = scene.tryGet<Hierarchy>(parent);
    return node ? node->firstChild() : EntityId{};
}

UIElement* shownElement(const FrameContext& ctx, EntityId entity) {
    UIElement* element = ctx.scene.tryGet<UIElement>(entity);
    const bool hidden  = isHidden(ctx.hidden, entity) || hiddenByChoice(ctx, entity);
    if (!element || hidden || ctx.scene.has<UICanvas>(entity)) return nullptr;
    return element->opacity > glm::epsilon<float>() ? element : nullptr;
}

UIRect placedIn(const UIElement& element, const UIRect& parent, float scale) {
    const glm::vec2 asked  = element.size * scale + element.relativeSize * parent.size;
    const glm::vec2 size   = glm::max(asked, glm::vec2(0.0f));
    const glm::vec2 anchor = parent.pos + element.anchor * parent.size;
    return UIRect{anchor + element.position * scale - element.pivot * size, size};
}

void placeParts(Scene& scene, EntityId entity) {
    if (const UISlider* slider = scene.tryGet<UISlider>(entity)) {
        const float along = slider->fraction();
        if (UIElement* fill = scene.tryGet<UIElement>(slider->fill)) fill->relativeSize.x = along;
        if (UIElement* knob = scene.tryGet<UIElement>(slider->knob)) knob->anchor.x = along;
    }
    if (const UIToggle* toggle = scene.tryGet<UIToggle>(entity)) {
        if (UIElement* knob = scene.tryGet<UIElement>(toggle->knob)) {
            knob->anchor.x = toggle->on ? 1.0f : 0.0f;
            knob->pivot.x  = knob->anchor.x;
        }
    }
    if (const UIChoice* choice = scene.tryGet<UIChoice>(entity)) {
        if (UIText* text = scene.tryGet<UIText>(choice->text)) {
            const size_t index = static_cast<size_t>(choice->index);
            if (choice->index < 0 || index >= choice->options.size()) text->text.clear();
            else if (text->text != choice->options[index]) text->text = choice->options[index];
        }
    }
}

// The choice a UISetting names is set before the event tells the game.
void changedByPlayer(FrameContext& ctx, EntityId control, float value) {
    chooseFrom(ctx, control);
    ctx.events.enqueue(UIValueEvent{control, value});
}

void stepChoice(FrameContext& ctx, EntityId button) {
    ctx.scene.forEach<UIChoice>([&](EntityId entity, UIChoice& choice) {
        const int by = button == choice.next ? 1 : (button == choice.back ? -1 : 0);
        if (by == 0 || choice.options.empty()) return;
        // From an index out of range, a step goes to the first option, or to the last one for the back arrow.
        const int count = static_cast<int>(choice.options.size());
        const bool inRange = choice.index >= 0 && choice.index < count;
        const int from = inRange ? choice.index : (by > 0 ? -1 : count);
        const int to   = std::clamp(from + by, 0, count - 1);
        if (to == choice.index) return;
        choice.index = to;
        changedByPlayer(ctx, entity, static_cast<float>(choice.index));
    });
}

bool dragSlider(UISlider& slider, const UIButton& button) {
    if (!(slider.maxValue > slider.minValue) || button.resolvedSize.x <= 0.0f) return false;
    const float along = glm::clamp(button.pointer.x / button.resolvedSize.x, 0.0f, 1.0f);
    float value = slider.minValue + along * (slider.maxValue - slider.minValue);
    if (slider.step > 0.0f) {
        value = slider.minValue + std::round((value - slider.minValue) / slider.step) * slider.step;
        value = std::min(value, slider.maxValue);
    }
    if (value == slider.value) return false;
    slider.value = value;
    return true;
}

void releaseOn(FrameContext& ctx, EntityId entity, const UIButton& button) {
    Scene& scene = ctx.scene;
    if (UIToggle* toggle = scene.tryGet<UIToggle>(entity)) {
        toggle->on = !toggle->on;
        changedByPlayer(ctx, entity, toggle->on ? 1.0f : 0.0f);
    }
    stepChoice(ctx, entity);
    if (const UITab* tab = scene.tryGet<UITab>(entity)) chooseTab(scene, entity, *tab);
    if (const UIKeyBinding* key = scene.tryGet<UIKeyBinding>(entity)) {
        ctx.input.rebindOnNextPress(key->action, key->scale);
    }
    if (scene.has<UITextField>(entity)) {
        TextFields::click(ctx, entity, button.pointer.x, button.resolvedSize.x);
    }
    ctx.events.enqueue(UIClickEvent{entity});
}

} // namespace

void UISystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("UISystem");

    m_drawData.clear();
    ctx.ui = &m_drawData;
    const bool covered = ctx.sceneChange.covered();
    m_stats.add(StatsWindow::Frame{ctx.clock.deltaTime(), ctx.times, ctx.net.link(), covered});
    // An element that is not laid out in this frame keeps an empty rect.
    ctx.scene.forEach<UIElement>([](EntityId, UIElement& element) { element.screenRect = {}; });

    freeCursorForMenus(ctx);

    const HostChrome::ViewportRect vp = ctx.chrome.viewportIn(ctx.window.get());
    const glm::vec2 screen(static_cast<float>(vp.width), static_cast<float>(vp.height));
    const UIRect    viewport{glm::vec2(0.0f), screen};
    const bool shown = vp.width > 0 && vp.height > 0;
    readPointer(ctx, vp);

    // While the host shows another view in place of the game's, the UI is not drawn.
    if (shown && !ctx.chrome.viewTaken) {
        resolveInteraction(ctx, covered);
        showHints(ctx.scene, m_pointerIsOurs ? m_drawData.pointerTarget : EntityId{});
        TextFields::type(ctx);
        layOutCanvases(ctx, viewport);
        if (FrameRateReadout::shown(ctx)) m_frameRate.write(ctx, m_stats, m_writer, m_drawData, viewport);
    } else {
        clearHits();
    }
    TextFields::settle(ctx);
    publishBlockers(ctx, shown && covered ? viewport : UIRect{});
    // A slider sets its choice in every frame of a drag, and its file is written once.
    if (!ctx.input.held(InputActions::UI_CLICK)) ctx.player.saveChanges();
}

void UISystem::freeCursorForMenus(FrameContext& ctx) {
    ctx.cursor.menu = !ctx.clock.isPaused() && topMenu(ctx.scene);
}

void pauseForMenus(FrameContext& ctx) {
    ctx.clock.setMenuShown(!ctx.clock.isPaused() && ctx.net.isOffline() && topMenu(ctx.scene));
}

void UISystem::readPointer(FrameContext& ctx, const HostChrome::ViewportRect& vp) {
    // The layout is in framebuffer pixels and the cursor in window pixels, which differ on a scaled display.
    const float scale = ctx.framebufferScale();
    m_pointerScale   = scale > 0.0f ? scale : 1.0f;
    m_viewportOrigin = {static_cast<float>(vp.x), static_cast<float>(vp.y)};
    m_pointer        = ctx.input.pointer() * scale - m_viewportOrigin;

    // A disabled cursor turns the view, so a HUD that its position crosses must not take the click.
    m_cursorFree = ctx.cursor.shown() != Platform::CursorMode::Disabled;

    // For hovering only: InputMap already hides the buttons and the wheel while the host's interface has the pointer.
    m_pointerIsOurs = m_cursorFree && !ctx.chrome.capturePointer && !ctx.sceneChange.covered();

    // A press that is not forgotten could become a click at some later release.
    if (!m_pointerIsOurs) m_pressedButton = {};
}

void UISystem::resolveInteraction(FrameContext& ctx, bool covered) {
    Scene& scene = ctx.scene;
    const size_t topmostIndex = topmostBlocker();
    const EntityId topmost = topmostIndex < m_blockers.size() ? m_blockers[topmostIndex].entity : EntityId{};
    m_drawData.pointerTarget = topmost;

    const bool down     = ctx.input.held(InputActions::UI_CLICK);
    const bool pressed  = !covered && ctx.input.pressed(InputActions::UI_CLICK);
    const bool released = ctx.input.released(InputActions::UI_CLICK);

    // One frame can hold both a press and a release. When the button is down at the end, the release belongs to the press before, as in a quick second click.
    const bool restruck = pressed && released && down;
    EntityId letGo = released && restruck ? m_pressedButton : EntityId{};
    if (pressed) m_pressedButton = scene.has<UIButton>(topmost) ? topmost : EntityId{};
    if (pressed && m_pressedButton != scene.state<TextFocus>().field) focusField(scene, {});
    if (released && !restruck) letGo = m_pressedButton;

    for (const ButtonHit& hit : m_buttons) {
        UIButton* button = scene.tryGet<UIButton>(hit.entity);
        if (!button) continue;

        // In reference pixels from the button's corner.
        button->pointer      = (m_pointer - hit.rect.pos) / hit.scale;
        button->resolvedSize = hit.rect.size / hit.scale;

        const bool isTopmost = button->interactable && m_pointerIsOurs && hit.entity == topmost;
        button->held = button->interactable && down && m_pressedButton == hit.entity;
        if (released && isTopmost && letGo == hit.entity) releaseOn(ctx, hit.entity, *button);

        // The slider follows the pointer wherever it goes while the press lasts.
        UISlider* slider = button->held ? scene.tryGet<UISlider>(hit.entity) : nullptr;
        if (slider && dragSlider(*slider, *button)) changedByPlayer(ctx, hit.entity, slider->value);

        if (!button->interactable)          button->state = UIButton::State::Disabled;
        else if (isTopmost && button->held) button->state = UIButton::State::Pressed;
        else if (isTopmost)                 button->state = UIButton::State::Hover;
        else                                button->state = UIButton::State::Normal;
    }

    if (released && !restruck) m_pressedButton = {};

    // The wheel that gameplay reads is zero over a blocker.
    const float wheel = covered ? 0.0f : ctx.input.uiWheel();
    if (wheel != 0.0f) scrollUnderPointer(scene, topmostIndex, wheel);
}

size_t UISystem::topmostBlocker() const {
    if (!m_cursorFree) return m_blockers.size();
    for (size_t index = m_blockers.size(); index-- > 0;) {
        // A row that is scrolled out of sight cannot be clicked.
        if (m_blockers[index].seen.contains(m_pointer)) return index;
    }
    return m_blockers.size();
}

void UISystem::scrollUnderPointer(Scene& scene, size_t topmost, float wheel) const {
    // A scroll view that was drawn after the topmost blocker is on it or inside it. Without one, it is the nearest that contains the blocker, so a panel on a list scrolls the list.
    const bool blocked = topmost < m_blockers.size();
    EntityId   target;
    for (auto view = m_scrollViews.rbegin(); view != m_scrollViews.rend() && !target; ++view) {
        const bool under = m_cursorFree && view->window.contains(m_pointer);
        if (under && !(blocked && topmost >= view->blockersBefore)) target = view->entity;
    }
    if (!target && blocked) {
        target = HierarchyOperations::findInSelfOrAncestors<UIScroll>(scene, m_blockers[topmost].entity);
    }

    UIScroll* scroll = scene.tryGet<UIScroll>(target);
    if (!scroll) return;
    // One wheel scrolls the axis that has more content than room, the vertical one first.
    const glm::vec2 room = scroll->range();
    const int axis = room.y > 0.0f ? 1 : 0;
    scroll->offset[axis] = glm::clamp(scroll->offset[axis] - wheel * scroll->wheelStep, 0.0f, room[axis]);
}

void UISystem::layOutCanvases(FrameContext& ctx, const UIRect& viewport) {
    clearHits();

    // The storage has no fixed order, so canvases with the same sortOrder are sorted by entity slot.
    m_canvases.clear();
    ctx.scene.forEach<UICanvas>([&](EntityId entity, const UICanvas& canvas) {
        if (!isHidden(ctx.hidden, entity)) {
            m_canvases.push_back(CanvasRef{canvas.sortOrder, entity, canvas.pausesGame});
        }
    });
    std::sort(
        m_canvases.begin(),
        m_canvases.end(),
        [](const CanvasRef& a, const CanvasRef& b) {
            if (a.sortOrder != b.sortOrder) return a.sortOrder < b.sortOrder;
            return a.entity.slot() < b.entity.slot();
        }
    );

    // A HUD below a menu that pauses the game would show through it.
    const auto pauses  = [](const CanvasRef& ref) { return ref.pausesGame; };
    const auto upToTop = std::find_if(m_canvases.rbegin(), m_canvases.rend(), pauses).base();
    m_canvases.erase(std::remove_if(m_canvases.begin(), upToTop, std::not_fn(pauses)), upToTop);

    for (const CanvasRef& ref : m_canvases) {
        const UICanvas& canvas = ctx.scene.get<UICanvas>(ref.entity);
        const UIPlace screen{viewport, viewport, UICanvas::scaleIn(canvas, viewport.size), 1.0f};
        layOutCanvas(ctx, ref.entity, screen);
    }
}

void UISystem::layOutCanvas(FrameContext& ctx, EntityId canvas, const UIPlace& screen) {
    Scene& scene = ctx.scene;
    m_open.assign(1, OpenElement{firstChildOf(scene, canvas), screen});
    while (!m_open.empty()) {
        OpenElement& parent = m_open.back();
        if (!parent.next) {
            const glm::vec2 drawn = closeElement(parent);
            m_open.pop_back();
            if (!m_open.empty()) m_open.back().contentMax = glm::max(m_open.back().contentMax, drawn);
            continue;
        }
        const EntityId child = parent.next;
        parent.next = scene.get<Hierarchy>(child).nextSibling();

        UIPlace slot = parent.content;
        if (parent.stack) {
            const UIElement* placed = shownElement(ctx, child);
            if (!placed) continue;
            const int along    = parent.stack->axis == UIStack::Axis::Horizontal ? 0 : 1;
            const float extent = std::max(
                placed->size[along] * slot.scale + placed->relativeSize[along] * slot.rect.size[along],
                0.0f
            );
            slot.rect.pos[along] += parent.taken;
            slot.rect.size[along] = extent;
            parent.taken += extent + parent.stack->spacing * slot.scale;
        }
        openElement(ctx, child, slot);
    }
}

void UISystem::openElement(FrameContext& ctx, EntityId entity, const UIPlace& parent) {
    Scene& scene = ctx.scene;
    UIElement* element = shownElement(ctx, entity);
    if (!element) return;
    const float opacity = parent.opacity * glm::min(element->opacity, 1.0f);
    if (opacity <= glm::epsilon<float>()) return;

    element->screenRect = placedIn(*element, parent.rect, parent.scale);
    const UIPlace place{element->screenRect, parent.clip, parent.scale, opacity};

    // Before anything is drawn, so that a UIChoice whose text is on the same entity already shows its current option.
    showSettings(ctx, entity, m_stats);
    placeParts(scene, entity);
    const UIPlace line    = TextFields::placeLine(ctx, entity, place);
    const bool drewImage  = drawImage(scene, entity, place);
    const bool drewButton = drawButton(scene, entity, place);
    const UIText* text    = scene.tryGet<UIText>(entity);
    glm::vec2 textMax     = nothingDrawn();
    if (text) textMax = m_writer.addText(m_drawData, line, *text, ctx.resources);
    // What a field cuts off its line gives nothing around it more to scroll.
    if (scene.has<UITextField>(entity)) textMax = nothingDrawn();

    // Text on a button is its caption.
    const bool draws  = drewImage || drewButton;
    const UIRect seen = parent.clip.intersected(element->screenRect);
    if (draws && element->blocksPointer && seen.size.x > 0.0f && seen.size.y > 0.0f) {
        m_blockers.push_back(Blocker{entity, seen});
    }

    UIScroll* scroll = scene.tryGet<UIScroll>(entity);
    const bool clips = scroll != nullptr || element->clipChildren;
    UIPlace content{element->screenRect, clips ? seen : parent.clip, parent.scale, opacity};
    if (scroll) {
        // The stored offset is clamped only afterwards, with the new content, so that one set in the frame in which a row was added reaches that row.
        scroll->viewSize = element->screenRect.size / parent.scale;
        content.rect.pos -= glm::clamp(scroll->offset, glm::vec2(0.0f), scroll->range()) * parent.scale;
        m_scrollViews.push_back(ScrollView{entity, seen, m_blockers.size()});
    }

    const glm::vec2 drawn = draws ? element->screenRect.max() : nothingDrawn();
    OpenElement open{firstChildOf(scene, entity), content, scene.tryGet<UIStack>(entity), scroll};
    open.clips = clips;
    open.own   = clips ? element->screenRect.max() : glm::max(drawn, textMax);
    m_open.push_back(open);
}

glm::vec2 UISystem::closeElement(const OpenElement& open) {
    if (UIScroll* scroll = open.scroll) {
        const glm::vec2 spread = glm::max(open.contentMax - open.content.rect.pos, glm::vec2(0.0f));
        scroll->contentSize = spread / open.content.scale;
        scroll->offset      = glm::clamp(scroll->offset, glm::vec2(0.0f), scroll->range());
    }
    return open.clips ? open.own : glm::max(open.own, open.contentMax);
}

bool UISystem::drawImage(const Scene& scene, EntityId entity, const UIPlace& place) {
    const UIImage* image = scene.tryGet<UIImage>(entity);
    if (!image) return false;
    m_writer.addShape(m_drawData, place, image->color, image->shape, image->texture);
    return true;
}

bool UISystem::drawButton(const Scene& scene, EntityId entity, const UIPlace& place) {
    const UIButton* button = scene.tryGet<UIButton>(entity);
    if (!button) return false;
    m_writer.addShape(m_drawData, place, tintOf(scene, entity, *button), button->shape);
    m_buttons.push_back(ButtonHit{entity, place.rect, place.scale});
    return true;
}

void UISystem::clearHits() {
    m_blockers.clear();
    m_buttons.clear();
    m_scrollViews.clear();
}

void UISystem::publishBlockers(FrameContext& ctx, const UIRect& cover) {
    m_blockingAreas.clear();
    const auto inWindow = [&](const UIRect& seen) {
        return glm::vec4((seen.pos + m_viewportOrigin) / m_pointerScale, seen.size / m_pointerScale);
    };
    // Wherever the pointer is now, because the next frame checks them against its own.
    std::optional<glm::vec4> waiting;
    if (m_cursorFree) {
        for (const Blocker& blocker : m_blockers) {
            m_blockingAreas.push_back(inWindow(blocker.seen));
            const UIKeyBinding* key = ctx.scene.tryGet<UIKeyBinding>(blocker.entity);
            if (key && ctx.input.rebinding(key->action, key->scale)) waiting = m_blockingAreas.back();
        }
    }
    if (cover.size.x > 0.0f && cover.size.y > 0.0f) m_blockingAreas.push_back(inWindow(cover));
    ctx.input.setPointerBlockers(m_blockingAreas);
    ctx.input.setRebindArea(waiting);
}

} // namespace Vkm::Engine

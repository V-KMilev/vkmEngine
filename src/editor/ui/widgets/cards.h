#pragma once

#include <imgui.h>

#include "ui/style/editor_icons.h"

namespace Vkm::Engine {

/**
 * @brief Draw a cross at the right end of the current line, in the danger color only under the pointer.
 *
 * @param id      Unique among the line's items.
 * @param tooltip Says what is removed.
 * @return Whether it was pressed.
 */
bool removeButton(const char* id, const char* tooltip);

/**
 * @brief The width that removeButton() takes at the end of a line, with the space before it.
 *
 * @return Screen pixels, for the widget before the cross to leave free.
 */
float removeRoom();

/**
 * @brief What a card's note says.
 *
 * Danger is for a component that does nothing.
 */
enum class Note { Info, Warning, Danger };

/**
 * @brief Draw a note in a card: the icon of its kind, and wrapped text in the kind's color.
 *
 * @param kind   Decides the icon and the color.
 * @param format The printf format of the text.
 */
void cardNote(Note kind, const char* format, ...) IM_FMTARGS(2);

/**
 * @brief Begin a component's card: a header that folds the rows under it.
 *
 * Always call endComponentCard() after this.
 *
 * @param title       The header's text, which is also the card's id.
 * @param icon        The card's icon, or None.
 * @param defaultOpen Whether the card starts expanded.
 * @param menu        The popup that the header's "..." button and a right click open, or null. The caller draws it before endComponentCard.
 * @return Whether the card is open.
 */
bool beginComponentCard(const char* title, EditorIcon icon, bool defaultOpen, const char* menu = nullptr);

/// End the card, right under its header when it drew no row, as a closed one.
void endComponentCard();

/**
 * @brief Draw a component that has no rows as a small chip with a cross that removes it.
 *
 * The chip is then ImGui's last item.
 *
 * @param title The chip's text, which is also its id.
 * @param icon  The component's icon.
 * @return Whether the cross was clicked.
 */
bool componentChip(const char* title, EditorIcon icon);

/**
 * @brief Draw the "..." button that opens the menu of a card's header or of a list's row.
 *
 * @param popup The popup to open. The caller draws it in the same id scope.
 * @param size  The button's side, in screen pixels.
 */
void menuButton(const char* popup, float size);

/**
 * @brief Draw a row that folds what follows it: a chevron and @p label.
 *
 * @param label      The text, which is also the id. What follows "###" is the id alone.
 * @param open       Changed by a click.
 * @param overridden Whether a prefab instance overrides one of the folded rows.
 * @param mixed      Whether one of the folded rows differs across the selection.
 * @return The value of @p open after the click.
 */
bool foldRow(const char* label, bool& open, bool overridden, bool mixed);

/**
 * @brief Draw a foldRow that keeps its state in ImGui's storage.
 *
 * When it returns true, call endFold() after the content.
 *
 * @param label       As in foldRow. The content gets an id scope of this name.
 * @param defaultOpen Whether it starts open.
 * @param overridden  As in foldRow.
 * @return Whether the fold is open.
 */
bool beginFold(const char* label, bool defaultOpen, bool overridden = false);
void endFold();

/// Opens the beginFold of the same id that is drawn next, as after a click that puts something into it.
void openFold(const char* label);

/**
 * @brief Draw the heading of a card's section, which folds its rows.
 *
 * The state is shared by every entity with that component.
 *
 * @param label       Also its id within the card.
 * @param defaultOpen Whether it starts open.
 * @param overridden  Whether a prefab instance overrides one of the rows.
 * @param mixed       Whether one of the rows differs across the selection.
 * @return Whether the fold is open.
 */
bool sectionFold(const char* label, bool defaultOpen, bool overridden, bool mixed);

/**
 * @brief Draw the "More" fold at the end of a card.
 *
 * The state is shared by every entity with that component.
 *
 * @param rows       How many rows it holds. With 0, nothing is drawn.
 * @param overridden Whether a prefab instance overrides one of the rows.
 * @param mixed      Whether one of the rows differs across the selection.
 * @return Whether the fold is open.
 */
bool moreFold(int rows, bool overridden, bool mixed);

} // namespace Vkm::Engine

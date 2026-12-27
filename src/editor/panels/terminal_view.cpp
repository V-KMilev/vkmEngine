#include "panels/terminal_view.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>
#include <vector>

#include <imgui_internal.h>

#include "system/loading/loading_palette.h"
#include "terminal/terminal.h"
#include "ui/style/editor_style.h"

namespace Vkm::Engine {

namespace {

constexpr int LEAST_COLUMNS = 20;  ///< With fewer, no program can draw itself.
constexpr int LEAST_ROWS    = 4;

constexpr float BOLD_STEP = 0.5f;  ///< How far apart the two are drawn that make a letter bold, in design pixels, as is the next one.
constexpr float LINE      = 1.0f;  ///< The thickness of a line below or through letters.
constexpr float SLANT     = 0.2f;  ///< How far an italic letter leans to the right, as a share of its height. The code face has no italics.

constexpr uint32_t INK    = LoadingPalette::TEXT;  ///< The color of letters that ask for none. Each color here is 0xRRGGBB.
constexpr uint32_t GROUND = Terminal::GROUND;
static_assert(
    EditorStyle::hexColor(GROUND).x == EditorStyle::FIELD.x && EditorStyle::hexColor(GROUND).y == EditorStyle::FIELD.y && EditorStyle::hexColor(GROUND).z == EditorStyle::FIELD.z,
    "a terminal looks like a text field"
);

// What the sixteen colors with a name look like: black, red, green, yellow, blue, magenta, cyan and white, and then each of them brighter.
constexpr uint32_t NAMED[] = {
    0x30323A, 0xE5566B, 0x6FCB83, 0xF2C44E, 0x5C9DF2, 0xC58AE0, 0x5CC8C8, 0xE6E0D8,
    0x938C85, 0xEE7F90, 0x93DDA3, 0xF8D77F, 0x97C0F7, 0xD9AEEE, 0x8ADFDF, 0xFFFFFF,
};

constexpr std::pair<ImGuiKey, TerminalKey> KEYS[] = {
    {ImGuiKey_Enter,     TerminalKey::Enter},     {ImGuiKey_KeypadEnter, TerminalKey::Enter},
    {ImGuiKey_Tab,       TerminalKey::Tab},       {ImGuiKey_Backspace,   TerminalKey::Backspace},
    {ImGuiKey_Escape,    TerminalKey::Escape},    {ImGuiKey_Insert,      TerminalKey::Insert},
    {ImGuiKey_UpArrow,   TerminalKey::Up},        {ImGuiKey_DownArrow,   TerminalKey::Down},
    {ImGuiKey_LeftArrow, TerminalKey::Left},      {ImGuiKey_RightArrow,  TerminalKey::Right},
    {ImGuiKey_Home,      TerminalKey::Home},      {ImGuiKey_End,         TerminalKey::End},
    {ImGuiKey_PageUp,    TerminalKey::PageUp},    {ImGuiKey_PageDown,    TerminalKey::PageDown},
    {ImGuiKey_Delete,    TerminalKey::Delete},    {ImGuiKey_F1,          TerminalKey::F1},
    {ImGuiKey_F2,        TerminalKey::F2},        {ImGuiKey_F3,          TerminalKey::F3},
    {ImGuiKey_F4,        TerminalKey::F4},        {ImGuiKey_F5,          TerminalKey::F5},
    {ImGuiKey_F6,        TerminalKey::F6},        {ImGuiKey_F7,          TerminalKey::F7},
    {ImGuiKey_F8,        TerminalKey::F8},        {ImGuiKey_F9,          TerminalKey::F9},
    {ImGuiKey_F10,       TerminalKey::F10},       {ImGuiKey_F11,         TerminalKey::F11},
    {ImGuiKey_F12,       TerminalKey::F12},
};

// Only what moves or deletes goes on while it is held. A second Enter would answer the next question, and a Ctrl+C that has copied would stop the program.
constexpr ImGuiKey GOING_ON[] = {
    ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_PageUp, ImGuiKey_PageDown, ImGuiKey_Backspace, ImGuiKey_Delete,
};

// Keys as a terminal sends them.
constexpr const char* TAKE_BACK = "\x1f";  ///< Ctrl+_, which takes back what was typed.
// By which Claude Code fetches from the clipboard what is no text.
#if defined(_WIN32)
constexpr const char* FETCH = "\x1bv";  ///< Alt+V
#else
constexpr const char* FETCH = "\x16";  ///< Ctrl+V
#endif

ImU32 shade(uint32_t color) { return IM_COL32((color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF, 255); }

uint32_t colorOf(uint16_t asked, uint32_t own) {
    if (asked == 0) return own;
    return asked & TerminalCell::MIXED ? TerminalCell::rgb(asked) : NAMED[asked - 1];
}

uint32_t groundOf(const TerminalCell& place) {
    return place.look & TerminalCell::REVERSED ? colorOf(place.ink, INK) : colorOf(place.ground, GROUND);
}

uint32_t inkOf(const TerminalCell& place) {
    const uint32_t ink = place.look & TerminalCell::REVERSED ? colorOf(place.ground, GROUND) : colorOf(place.ink, INK);
    if (!(place.look & TerminalCell::DIM)) return ink;
    // Halfway to its ground, each of the three parts for itself.
    return ((ink ^ groundOf(place)) >> 1 & 0x7F7F7F) + (ink & groundOf(place));
}

// ImGui's letters have 16 bits.
const ImFontGlyph* glyphOf(ImFontBaked* font, const TerminalCell& place) {
    const uint32_t letter = place.letter;
    if (letter <= ' ') return nullptr;
    const ImFontGlyph* glyph = font->FindGlyph(static_cast<ImWchar>(letter <= IM_UNICODE_CODEPOINT_MAX ? letter : IM_UNICODE_CODEPOINT_INVALID));
    return glyph->Visible ? glyph : nullptr;
}

// Each letter goes into its own place, as ImGui's own text would drift from the columns: a letter is no whole number of pixels wide, and a sign from another font is wider.
void drawLetters(ImDrawList* dl, const TerminalCell* places, int count, ImVec2 at, ImVec2 cell) {
    ImFontBaked* font = ImGui::GetFontBaked();
    const float bold  = EditorStyle::designScale() * BOLD_STEP;
    // Counted first, because a letter that is new to the font can begin a new draw command, which must not come between the corners of one.
    int letters = 0;
    for (int i = 0; i < count; ++i) {
        if (glyphOf(font, places[i])) letters += places[i].look & TerminalCell::BOLD ? 2 : 1;
    }
    dl->PrimReserve(letters * 6, letters * 4);
    for (int i = 0; i < count; ++i) {
        const TerminalCell& place = places[i];
        const ImFontGlyph* glyph  = glyphOf(font, place);
        if (!glyph) continue;
        const bool  wide   = i + 1 < count && places[i + 1].look & TerminalCell::HALF;
        const float room   = wide ? cell.x * 2.0f : cell.x;
        const float shrunk = glyph->AdvanceX < room + 1.0f ? 1.0f : room / glyph->AdvanceX;
        const float left   = at.x + static_cast<float>(i) * cell.x;
        const float top    = at.y + cell.y * (1.0f - shrunk) * 0.5f;
        const ImVec2 min(left + glyph->X0 * shrunk, top + glyph->Y0 * shrunk);
        const ImVec2 max(left + glyph->X1 * shrunk, top + glyph->Y1 * shrunk);
        // It leans about the line that letters stand on, so that they stay in their places.
        const float slant = place.look & TerminalCell::ITALIC ? SLANT : 0.0f;
        const float upper = (at.y + font->Ascent - min.y) * slant;
        const float lower = (at.y + font->Ascent - max.y) * slant;
        const ImU32 ink   = shade(inkOf(place));
        const auto draw = [&](float aside) {
            dl->PrimQuadUV(
                ImVec2(min.x + upper + aside, min.y), ImVec2(max.x + upper + aside, min.y), ImVec2(max.x + lower + aside, max.y), ImVec2(min.x + lower + aside, max.y),
                ImVec2(glyph->U0, glyph->V0), ImVec2(glyph->U1, glyph->V0), ImVec2(glyph->U1, glyph->V1), ImVec2(glyph->U0, glyph->V1), ink
            );
        };
        draw(0.0f);
        if (place.look & TerminalCell::BOLD) draw(bold);
    }
}

// How many places of a line are drawn. It keeps what stood past the last column before its terminal was made narrower.
int lengthOf(const TerminalScreen& screen, size_t line) {
    return std::min(static_cast<int>(screen.line(line).size()), screen.columns());
}

} // namespace

void TerminalView::draw(Terminal& terminal) {
    EditorStyle::pushCodeFont();
    const float pad = EditorStyle::px(EditorStyle::PAD);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad * 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorStyle::FIELD);
    const bool shown = ImGui::BeginChild("##screen", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleColor();
    if (shown) drawScreen(terminal);
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
}

void TerminalView::drawScreen(Terminal& terminal) {
    const TerminalScreen& screen = terminal.screen();
    const ImVec2 cell(std::round(ImGui::GetFontBaked()->GetCharAdvance('0')), ImGui::GetFontSize());
    const float rest = fit(terminal, cell);
    // Read before new lines can move it.
    const bool atEnd = ImGui::GetScrollY() >= ImGui::GetScrollMaxY();
    // The lines that went off for good take the view up with them.
    if (!atEnd) ImGui::SetScrollY(ImGui::GetScrollY() - (static_cast<float>(screen.firstLine()) - static_cast<float>(m_first)) * cell.y);
    m_first = screen.firstLine();

    const Grid grid{ImGui::GetCursorScreenPos(), cell, m_first};
    const bool typing = passInput(terminal, grid);
    // A program that nobody uses right now leaves the clipboard as it is.
    if (typing && !terminal.copied().empty()) ImGui::SetClipboardText(terminal.copied().c_str());

    // No half line stands in the padding above the first one.
    const ImRect inner = ImGui::GetCurrentWindow()->InnerRect;
    ImGui::PushClipRect(ImVec2(inner.Min.x, inner.Min.y + ImGui::GetStyle().WindowPadding.y), inner.Max, true);
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(screen.endLine() - m_first), cell.y);
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) drawLine(screen, grid, m_first + static_cast<size_t>(i));
    }
    if (screen.cursorShown() && terminal.running()) drawCursor(screen, grid, typing);
    ImGui::PopClipRect();
    // Below the last row, so that the first one in sight is a whole one.
    ImGui::Dummy(ImVec2(0.0f, rest));
    if (atEnd || m_toEnd) ImGui::SetScrollHereY(1.0f);
    m_toEnd = false;
}

float TerminalView::fit(Terminal& terminal, ImVec2 cell) const {
    const ImVec2 pad = ImGui::GetStyle().WindowPadding;
    // The bar at the side is counted in from the start, so that no letter moves when it comes.
    const float width  = ImGui::GetWindowWidth() - pad.x * 2.0f - ImGui::GetStyle().ScrollbarSize;
    const float height = ImGui::GetWindowHeight() - pad.y * 2.0f;
    const int   rows   = std::max(LEAST_ROWS, static_cast<int>(height / cell.y));
    // While a border is dragged, the program would draw all of itself again in every frame.
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) terminal.resize(std::max(LEAST_COLUMNS, static_cast<int>(width / cell.x)), rows);
    return std::max(0.0f, height - static_cast<float>(rows) * cell.y);
}

bool TerminalView::passInput(Terminal& terminal, const Grid& grid) {
    const TerminalScreen& screen = terminal.screen();
    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const ImGuiID id = ImGui::GetID("##keys");
    ImGui::ItemAdd(window->InnerRect, id);
    const bool hovered = ImGui::ItemHoverable(window->InnerRect, id, ImGuiItemFlags_None);
    const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    if (hovered && clicked) ImGui::FocusWindow(window);

    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy);
    if (g.ActiveId == id && clicked && !hovered) ImGui::ClearActiveID();
    else if (g.ActiveId == 0 && focused)         ImGui::SetActiveID(id, window);
    if (g.ActiveId != id) return false;
    // As in ImGui's own text field: what lies beside it can be clicked while it has the keyboard.
    g.ActiveIdAllowOverlap = !g.IO.MouseDown[ImGuiMouseButton_Left];
    // But for Ctrl+Tab, which goes on to another window.
    ImGui::SetActiveIdUsingAllKeyboardKeys();
    g.ActiveIdUsingAllKeyboardKeys = !g.IO.KeyCtrl;

    const auto count  = static_cast<float>(screen.endLine() - grid.first);
    const auto line   = static_cast<size_t>(std::clamp((g.IO.MousePos.y - grid.at.y) / grid.cell.y, 0.0f, count - 1.0f));
    const auto column = static_cast<int>(std::clamp((g.IO.MousePos.x - grid.at.x) / grid.cell.x + 0.5f, 0.0f, static_cast<float>(screen.columns())));
    select({grid.first + line, column});
    // A key that closed a dialog in this frame was meant for the dialog.
    if (g.ActiveIdPreviousFrame == id) passKeys(terminal, id);

    ImGuiPlatformImeData& ime  = g.PlatformImeData;
    const TerminalPlace cursor = screen.cursor();
    ime.WantVisible     = true;
    ime.WantTextInput   = true;
    ime.InputPos        = ImVec2(grid.at.x + static_cast<float>(cursor.column) * grid.cell.x, grid.at.y + static_cast<float>(cursor.line - grid.first) * grid.cell.y);
    ime.InputLineHeight = grid.cell.y;
    ime.ViewportId      = window->Viewport->ID;
    return true;
}

void TerminalView::passKeys(Terminal& terminal, ImGuiID id) {
    const ImGuiIO& io = ImGui::GetIO();
    // The right Alt writes signs on many keyboards, as Ctrl and Alt together do on Windows. They come as letters.
    const TerminalMods mods{io.KeyShift, io.KeyCtrl && !io.KeyAlt, ImGui::IsKeyDown(ImGuiKey_LeftAlt, id) && !io.KeyCtrl};

    // In the order in which they were pressed, as a slow frame can bring more than one.
    std::vector<ImGuiKey> keys;
    for (const ImGuiInputEvent& event : ImGui::GetCurrentContext()->InputEventsTrail) {
        if (event.Type == ImGuiInputEventType_Key && event.Key.Down && ImGui::IsKeyPressed(event.Key.Key, ImGuiInputFlags_None, id)) keys.push_back(event.Key.Key);
    }
    for (const ImGuiKey key : GOING_ON) {
        if (ImGui::IsKeyPressed(key, ImGuiInputFlags_Repeat, id) && !ImGui::IsKeyPressed(key, ImGuiInputFlags_None, id)) keys.push_back(key);
    }

    bool typed = !io.InputQueueCharacters.empty();
    for (const ImGuiKey key : keys) {
        const auto known = std::find_if(std::begin(KEYS), std::end(KEYS), [key](const auto& row) { return row.first == key; });
        if (mods.ctrl && (mods.shift || selected()) && key == ImGuiKey_C) {
            copy(terminal);
            continue;
        }
        if ((mods.ctrl && key == ImGuiKey_V) || (mods.shift && key == ImGuiKey_Insert)) paste(terminal);
        // The key itself would stop the program, and no shell is there to let it go on.
        else if (mods.ctrl && key == ImGuiKey_Z)                                    terminal.write(TAKE_BACK);
        else if ((mods.ctrl || mods.alt) && key >= ImGuiKey_A && key <= ImGuiKey_Z) terminal.type(static_cast<char32_t>('a' + (key - ImGuiKey_A)), mods);
        else if (known != std::end(KEYS) && !(mods.ctrl && key == ImGuiKey_Tab))    terminal.press(known->second, mods);
        else continue;
        typed = true;
    }
    for (const ImWchar letter : io.InputQueueCharacters) {
        if (letter >= ' ' && letter != 0x7F) terminal.type(letter, {});
    }
    if (!typed) return;
    m_toEnd = true;
    m_from  = m_to;
}

void TerminalView::select(TerminalPlace under) {
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_from = m_to = under;
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) m_to = under;
}

void TerminalView::copy(const Terminal& terminal) {
    const auto [from, to] = std::minmax(m_from, m_to);
    if (const std::string text = terminal.screen().text(from, to); !text.empty()) ImGui::SetClipboardText(text.c_str());
    m_from = m_to;
}

void TerminalView::paste(Terminal& terminal) {
    const char* text = ImGui::GetClipboardText();
    if (text && *text) terminal.paste(text);
    else               terminal.write(FETCH);
}

void TerminalView::drawLine(const TerminalScreen& screen, const Grid& grid, size_t line) const {
    const TerminalCell* places = screen.line(line).data();
    const int end = lengthOf(screen, line);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 at(grid.at.x, grid.at.y + static_cast<float>(line - grid.first) * grid.cell.y);
    const auto fill = [&](int from, int to, float top, float bottom, ImU32 color) {
        dl->AddRectFilled(ImVec2(at.x + static_cast<float>(from) * grid.cell.x, at.y + top), ImVec2(at.x + static_cast<float>(to) * grid.cell.x, at.y + bottom), color);
    };
    const float thick  = std::max(1.0f, EditorStyle::px(LINE));
    const float middle = std::round(grid.cell.y * 0.5f);
    constexpr uint32_t LINED = TerminalCell::UNDERLINED | TerminalCell::STRUCK;
    const auto alike = [](const TerminalCell& a, const TerminalCell& b) { return groundOf(a) == groundOf(b) && ((a.look ^ b.look) & LINED) == 0; };
    for (int from = 0, to = 0; from < end; from = to) {
        const TerminalCell& first = places[from];
        while (to < end && alike(first, places[to])) ++to;
        if (groundOf(first) != GROUND)             fill(from, to, 0.0f, grid.cell.y, shade(groundOf(first)));
        if (first.look & TerminalCell::UNDERLINED) fill(from, to, grid.cell.y - thick * 2.0f, grid.cell.y - thick, shade(inkOf(first)));
        if (first.look & TerminalCell::STRUCK)     fill(from, to, middle, middle + thick, shade(inkOf(first)));
    }
    const auto [from, to] = std::minmax(m_from, m_to);
    if (selected() && line >= from.line && line <= to.line) {
        fill(line == from.line ? from.column : 0, line == to.line ? to.column : screen.columns(), 0.0f, grid.cell.y, ImGui::GetColorU32(ImGuiCol_TextSelectedBg));
    }
    drawLetters(dl, places, end, at, grid.cell);
}

void TerminalView::drawCursor(const TerminalScreen& screen, const Grid& grid, bool typing) const {
    const TerminalPlace cursor = screen.cursor();
    const ImVec2 min(grid.at.x + static_cast<float>(cursor.column) * grid.cell.x, grid.at.y + static_cast<float>(cursor.line - grid.first) * grid.cell.y);
    const ImVec2 max(min.x + grid.cell.x, min.y + grid.cell.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (!typing) {
        dl->AddRect(min, max, ImGui::GetColorU32(ImGuiCol_InputTextCursor));
        return;
    }
    dl->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_InputTextCursor));
    if (cursor.column >= lengthOf(screen, cursor.line)) return;
    TerminalCell under = screen.line(cursor.line)[static_cast<size_t>(cursor.column)];
    under.ink  = under.ground = 0;
    under.look = TerminalCell::REVERSED | (under.look & TerminalCell::BOLD);
    drawLetters(dl, &under, 1, min, grid.cell);
}

} // namespace Vkm::Engine

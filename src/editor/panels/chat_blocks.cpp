#include "panels/chat_blocks.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>
#include <string_view>

#include <imgui_internal.h>

#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"

namespace Vkm::Engine {

namespace {

using Kind  = ChatBlock::Kind;
using Style = ChatSpan::Style;
using Row   = std::vector<ChatBlock::Cell>;

// In design pixels.
constexpr float LINE_GAP     = 2.0f;   ///< Between two lines of a paragraph.
constexpr float CODE_INSET   = 2.0f;   ///< From a word of code to the edge of its plate.
constexpr float LEAST_COLUMN = 90.0f;  ///< Of a table, where the words of a column wrap. A window with less room scrolls the table sideways.

constexpr const char* BULLET = "\xe2\x80\xa2";

ImFont* fontOf(const ChatSpan& span, bool strong) {
    ImFont* font = span.style == Style::Code ? EditorStyle::codeFont()
        : strong || span.style == Style::Strong ? EditorStyle::headingFont()
        : nullptr;
    return font ? font : ImGui::GetFont();
}

// In whole pixels, where ImGui puts a text's first letter.
float widthOf(ImFont* font, std::string_view words) {
    return std::ceil(font->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, 0.0f, words.data(), words.data() + words.size()).x);
}

// The next words go to a new line where they do not fit any more.
class WordFlow {
    public:
        explicit WordFlow(const ImVec4& ink)
            : m_draw(ImGui::GetWindowDrawList())
            , m_from(ImGui::GetCursorScreenPos())
            , m_width(ImGui::GetContentRegionAvail().x)
            , m_ink(ImGui::GetColorU32(ink))
        {}
        ~WordFlow() = default;

        WordFlow(const WordFlow& other) = delete;
        WordFlow& operator=(const WordFlow& other) = delete;

        WordFlow(WordFlow && other) = delete;
        WordFlow& operator=(WordFlow && other) = delete;

    public:
        void add(ImFont* font, const ChatSpan& span) {
            m_pieces.clear();
            std::string_view text = span.text;
            for (size_t end = text.find('\n'); end != std::string_view::npos; end = text.find('\n')) {
                flow(font, text.substr(0, end), span.style);
                text.remove_prefix(end + 1);
                beginLine(text);
            }
            flow(font, text, span.style);
            if (span.style == Style::Link) makeLink(span.href);
        }

        // Makes what was drawn one item.
        void finish() {
            ImGui::SetCursorScreenPos(m_from);
            ImGui::Dummy(ImVec2(m_width, m_at.y + ImGui::GetTextLineHeight()));
        }

    private:
        void flow(ImFont* font, std::string_view text, Style style) {
            const std::string_view word = text.substr(0, text.find(' ', text.find_first_not_of(' ')));
            if (m_at.x > 0.0f && m_at.x + widthOf(font, word) > m_width) beginLine(text);
            while (!text.empty()) {
                const char* from = text.data();
                const char* fits = font->CalcWordWrapPosition(ImGui::GetFontSize(), from, from + text.size(), m_width - m_at.x);
                draw(font, text.substr(0, static_cast<size_t>(fits - from)), style);
                text.remove_prefix(static_cast<size_t>(fits - from));
                if (!text.empty()) beginLine(text);
            }
        }

        void beginLine(std::string_view& text) {
            m_at = ImVec2(0.0f, m_at.y + ImGui::GetTextLineHeight() + EditorStyle::px(LINE_GAP));
            text.remove_prefix(std::min(text.find_first_not_of(' '), text.size()));
        }

        void draw(ImFont* font, std::string_view words, Style style) {
            const ImVec2 at(m_from.x + m_at.x, m_from.y + m_at.y);
            const float width = widthOf(font, words);
            const ImRect piece(at, ImVec2(at.x + width, at.y + ImGui::GetTextLineHeight()));
            if (style == Style::Code) {
                const float inset = EditorStyle::px(CODE_INSET);
                ImRect plate = piece;
                plate.Expand(ImVec2(inset, 0.0f));
                m_draw->AddRectFilled(plate.Min, plate.Max, ImGui::GetColorU32(EditorStyle::RAISED), inset);
            }
            const ImU32 ink = style == Style::Link ? ImGui::GetColorU32(ImGuiCol_TextLink) : m_ink;
            m_draw->AddText(font, ImGui::GetFontSize(), at, ink, words.data(), words.data() + words.size());
            m_pieces.push_back(piece);
            m_at.x += width;
        }

        // Has a click on the words that were added last open the address.
        void makeLink(const std::string& address) {
            bool pointed = false;
            bool pressed = false;
            for (const ImRect& piece : m_pieces) {
                if (piece.GetWidth() <= 0.0f) continue;
                ImGui::SetCursorScreenPos(piece.Min);
                ImGui::PushID(m_links++);
                pressed |= ImGui::InvisibleButton("##link", piece.GetSize());
                pointed |= ImGui::IsItemHovered();
                itemTip("%s", address.c_str());
                ImGui::PopID();
            }
            if (pressed) ImGui::GetPlatformIO().Platform_OpenInShellFn(ImGui::GetCurrentContext(), address.c_str());
            if (!pointed) return;
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            for (const ImRect& piece : m_pieces) m_draw->AddLine(piece.GetBL(), piece.GetBR(), ImGui::GetColorU32(ImGuiCol_TextLink));
        }

    private:
        ImDrawList*         m_draw;
        ImVec2              m_from;            ///< The top left corner, on the screen.
        float               m_width;
        ImU32               m_ink;
        ImVec2              m_at{0.0f, 0.0f};  ///< Where the next word goes, from the corner.
        std::vector<ImRect> m_pieces;          ///< Where the words that were added last stand, one for each line.
        int                 m_links = 0;       ///< How many pieces of links there are, which gives each an id.
};

void drawSpans(const std::vector<ChatSpan>& spans, bool strong = false, const ImVec4& ink = EditorStyle::TEXT) {
    WordFlow flow(ink);
    for (const ChatSpan& span : spans) flow.add(fontOf(span, strong), span);
    flow.finish();
}

void drawItem(const ChatBlock& item) {
    const char* mark   = item.mark.empty() ? BULLET : item.mark.c_str();
    const float step   = EditorStyle::px(EditorStyle::INDENT);
    const float at     = ImGui::GetCursorPosX() + step * static_cast<float>(item.depth);
    const float column = std::max(step, ImGui::CalcTextSize(mark).x + EditorStyle::px(EditorStyle::TIGHT));
    ImGui::SetCursorPosX(at);
    ImGui::TextUnformatted(mark);
    ImGui::SameLine(at + column);
    drawSpans(item.spans);
}

void drawQuote(const std::vector<ChatSpan>& spans) {
    const ImVec2 at  = ImGui::GetCursorScreenPos();
    const float step = EditorStyle::px(EditorStyle::INDENT);
    ImGui::Indent(step);
    drawSpans(spans, false, EditorStyle::TEXT_SECONDARY);
    ImGui::Unindent(step);
    const ImVec2 end(at.x + EditorStyle::px(EditorStyle::RULE_LINE), ImGui::GetItemRectMax().y);
    ImGui::GetWindowDrawList()->AddRectFilled(at, end, ImGui::GetColorU32(EditorStyle::TEXT_SECONDARY));
}

void drawCode(const std::string& code) {
    beginBox("##code", EditorStyle::FIELD, ImGuiWindowFlags_HorizontalScrollbar);
    EditorStyle::pushCodeFont();
    ImGui::TextUnformatted(code.data(), code.data() + code.size());
    ImGui::PopFont();
    ImGui::EndChild();
}

// How wide each column is while no words of it wrap.
std::vector<float> columnWidths(const std::vector<Row>& rows) {
    std::vector<float> widths(rows.front().size());
    for (const Row& row : rows) {
        for (size_t column = 0; column < row.size(); ++column) {
            float width = 0.0f;
            for (const ChatSpan& span : row[column]) width += widthOf(fontOf(span, &row == &rows.front()), span.text);
            widths[column] = std::max(widths[column], width);
        }
    }
    return widths;
}

void drawTable(const std::vector<Row>& rows) {
    beginBox("##table", EditorStyle::FIELD, ImGuiWindowFlags_HorizontalScrollbar);
    const std::vector<float> widths = columnWidths(rows);
    const float between = ImGui::GetStyle().CellPadding.x * 2.0f;
    float least = 0.0f;
    for (const float width : widths) least += std::min(width, EditorStyle::px(LEAST_COLUMN)) + between;
    const float room  = std::max(ImGui::GetContentRegionAvail().x, least);
    const float share = room / static_cast<float>(widths.size()) - between;
    if (ImGui::BeginTable("##rows", static_cast<int>(widths.size()), ImGuiTableFlags_BordersInnerH, ImVec2(room, 0.0f))) {
        // A column that needs less than its share gets what it needs, and the others share the rest.
        for (const float width : widths) {
            if (width <= share) ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, width);
            else                ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch);
        }
        int cell = 0;
        for (const Row& row : rows) {
            for (const ChatBlock::Cell& spans : row) {
                ImGui::TableNextColumn();
                ImGui::PushID(cell++);
                drawSpans(spans, &row == &rows.front());
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void drawBlock(const ChatBlock& block) {
    switch (block.kind) {
        case Kind::Paragraph: drawSpans(block.spans); break;
        case Kind::Heading:   drawSpans(block.spans, true); break;
        case Kind::Item:      drawItem(block); break;
        case Kind::Quote:     drawQuote(block.spans); break;
        case Kind::Code:      drawCode(block.code); break;
        case Kind::Table:     drawTable(block.rows); break;
    }
}

} // namespace

void beginBox(const char* id, const ImVec4& fill, ImGuiWindowFlags flags) {
    const float pad = EditorStyle::px(EditorStyle::PAD);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, fill);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, EditorStyle::px(EditorStyle::RADIUS_FIELD));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
    // Measured out of sight too, where ImGui otherwise keeps the height it began with.
    const ImGuiChildFlags child = ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize | ImGuiChildFlags_AlwaysUseWindowPadding;
    ImGui::BeginChild(id, ImVec2(0.0f, 0.0f), child, flags);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

void drawGap() { ImGui::Dummy(ImVec2(0.0f, EditorStyle::px(EditorStyle::TIGHT))); }

void drawBlocks(const std::vector<ChatBlock>& blocks) {
    for (size_t i = 0; i < blocks.size(); ++i) {
        const bool listed = blocks[i].kind == Kind::Item;
        if (i > 0 && !(listed && blocks[i - 1].kind == Kind::Item)) drawGap();
        ImGui::PushID(static_cast<int>(i));
        drawBlock(blocks[i]);
        ImGui::PopID();
    }
}

} // namespace Vkm::Engine

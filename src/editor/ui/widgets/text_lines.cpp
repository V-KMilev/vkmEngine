#include "ui/widgets/text_lines.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

#include <imgui.h>

#include "base/utf8.h"

namespace Vkm::Engine {

namespace {

constexpr const char* CUT = "...";

} // namespace

MiddleCut middleCut(std::string_view text, float maxWidth) {
    MiddleCut kept;
    kept.head = kept.tail = text.size();
    if (ImGui::CalcTextSize(text.data(), text.data() + text.size()).x <= maxWidth) return kept;

    ImFontBaked* baked = ImGui::GetFontBaked();
    const float  scale = ImGui::GetFontSize() / baked->Size;
    // The width of the character at the index, as CalcTextSize measures it. Moves the index past it.
    const auto advance = [&](size_t& at) {
        char32_t c = Utf8::next(text, at);
        if (c > IM_UNICODE_CODEPOINT_MAX) c = IM_UNICODE_CODEPOINT_INVALID;
        return baked->GetCharAdvance(static_cast<ImWchar>(c)) * scale;
    };
    const float budget = maxWidth - ImGui::CalcTextSize(CUT).x;
    size_t head = 0;
    size_t tail = text.size();
    float used = 0.0f;
    kept.cut = true;
    for (;;) {
        size_t grown = head;
        const float front = advance(grown);
        if (grown >= tail || used + front > budget) break;
        head = grown;
        used += front;
        kept.headWidth += front;

        const size_t back = Utf8::previous(text, tail);
        size_t after = back;
        const float end = advance(after);
        if (back <= head || used + end > budget) break;
        tail = back;
        used += end;
    }
    kept.head = head;
    kept.tail = tail;
    return kept;
}

bool drawElided(ImDrawList* dl, const ImVec2& at, ImU32 ink, std::string_view text, float maxWidth) {
    const char* begin   = text.data();
    const char* end     = begin + text.size();
    const MiddleCut cut = middleCut(text, maxWidth);
    if (!cut.cut) {
        dl->AddText(at, ink, begin, end);
        return false;
    }
    const float dots = at.x + cut.headWidth;
    dl->AddText(at, ink, begin, begin + cut.head);
    dl->AddText(ImVec2(dots, at.y), ink, CUT);
    dl->AddText(ImVec2(dots + ImGui::CalcTextSize(CUT).x, at.y), ink, begin + cut.tail, end);
    return true;
}

std::string elidedLine(const char* text, float maxWidth) {
    const std::string_view line = (text && text[0]) ? text : "(unnamed)";
    const MiddleCut cut = middleCut(line, maxWidth);
    if (!cut.cut) return std::string(line);
    return std::string(line.substr(0, cut.head)) + CUT + std::string(line.substr(cut.tail));
}

namespace {

struct EndCut {
    const char* end   = nullptr;
    float       width = 0.0f;  ///< In pixels, with the "..." when it is cut.
    bool        cut   = false;
};

EndCut endCut(const char* begin, const char* end, float most) {
    EndCut line;
    line.end   = end;
    line.width = ImGui::CalcTextSize(begin, end).x;
    if (line.width <= most) return line;
    const float  dots = ImGui::CalcTextSize(CUT).x;
    const float  size = ImGui::GetFontSize();
    const ImVec2 kept = ImGui::GetFont()->CalcTextSizeA(size, most - dots, 0.0f, begin, end, &line.end);
    line.width = kept.x + dots;
    line.cut   = true;
    return line;
}

} // namespace

TwoLines twoLines(std::string_view text, float most) {
    ImFont*     font = ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    TwoLines lines;
    lines.first    = text.data();
    lines.firstEnd = lines.first + text.size();
    lines.width    = ImGui::CalcTextSize(lines.first, lines.firstEnd).x;
    if (lines.width <= most) return lines;

    const char* end = lines.firstEnd;
    lines.firstEnd  = font->CalcWordWrapPosition(size, lines.first, end, most);
    lines.second    = lines.firstEnd;
    while (lines.second < end && *lines.second == ' ') ++lines.second;
    const EndCut second = endCut(lines.second, end, most);
    lines.secondEnd = second.end;
    lines.cut       = second.cut;
    lines.width     = std::max(ImGui::CalcTextSize(lines.first, lines.firstEnd).x, second.width);
    return lines;
}

void textLines(const TwoLines& lines) {
    ImGui::TextUnformatted(lines.first, lines.firstEnd);
    if (!lines.second) return;
    ImGui::TextUnformatted(lines.second, lines.secondEnd);
    if (!lines.cut) return;
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::TextUnformatted(CUT);
}

NumberText groupedNumber(uint64_t n) {
    char digits[24];
    const int count = std::snprintf(digits, sizeof(digits), "%llu", static_cast<unsigned long long>(n));
    NumberText text;
    int at = 0;
    for (int i = 0; i < count; ++i) {
        if (i > 0 && (count - i) % 3 == 0) text.buf[at++] = ',';
        text.buf[at++] = digits[i];
    }
    return text;
}

CountText countText(uint64_t done, uint64_t total) {
    CountText text;
    std::snprintf(text.buf, sizeof(text.buf), "%s / %s", groupedNumber(done).buf, groupedNumber(total).buf);
    return text;
}

float countWidth(uint64_t total) {
    // As many digits as the total, each as wide as the widest digit, and the same commas.
    float figure = 0.0f;
    for (const char* digit : {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"}) {
        figure = std::max(figure, ImGui::CalcTextSize(digit).x);
    }
    const NumberText owed = groupedNumber(total);
    const char* end = owed.buf + std::strlen(owed.buf);
    const auto commas = std::count(owed.buf, end, ',');
    const float figures = figure * static_cast<float>(end - owed.buf - commas);
    const float marks   = ImGui::CalcTextSize(",").x * static_cast<float>(commas);
    return figures + marks + ImGui::CalcTextSize(" / ").x + ImGui::CalcTextSize(owed.buf).x;
}


void clippedLine(const char* text, float maxWidth, bool dim) {
    const std::string line = elidedLine(text, maxWidth);
    if (dim) ImGui::TextDisabled("%s", line.c_str());
    else     ImGui::TextUnformatted(line.c_str());
}


void inlineIcon(EditorIcon icon, float size, ImU32 color) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(size, size));
    drawEditorIcon(
        ImGui::GetWindowDrawList(),
        icon,
        ImVec2(p.x + size * 0.5f, p.y + size * 0.5f),
        size * 0.40f,
        color
    );
}

} // namespace Vkm::Engine

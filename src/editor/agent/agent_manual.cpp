#include "agent/agent_manual.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "agent/agent_tools.h"
#include "base/utf8.h"
#include "io/list_files.h"
#include "io/project/roots.h"
#include "search.h"

namespace Vkm::Engine::AgentManual {

namespace {

constexpr const char* FOLDER    = "docs";
constexpr const char* EXTENSION = ".md";

constexpr size_t MOST_FOUND = 30;   ///< How many sections a search names. More say that the words are too common.
constexpr size_t LINE_SHOWN = 160;  ///< How much of a line a search shows, in bytes. A line of Markdown is a whole paragraph.

struct Page {
    std::string           name;  ///< Its path in the manual, without the extension.
    std::filesystem::path file;
};

struct Section {
    std::string_view heading;
    size_t           level = 0;  ///< The number of `#` before it.
    size_t           begin = 0;  ///< In the page's text, where the heading's line begins.
    size_t           end   = 0;  ///< Where the next heading begins, of any level.
};

std::vector<Page> pages() {
    const std::filesystem::path folder = Roots::engineRoot() / FOLDER;
    std::vector<Page> found;
    const auto files = listFiles(folder, Walk::Tree);
    if (!files) return found;
    for (const std::filesystem::path& file : *files) {
        if (file.extension() != EXTENSION) continue;
        std::filesystem::path name = file.lexically_relative(folder);
        found.push_back({name.replace_extension().generic_string(), file});
    }
    return found;
}

std::vector<Section> sectionsOf(std::string_view text) {
    std::vector<Section> sections;
    for (size_t at = 0; at < text.size();) {
        const size_t line = std::min(text.find('\n', at), text.size());
        const std::string_view words = text.substr(at, line - at);
        const size_t level = std::min(words.find_first_not_of('#'), words.size());
        if (level > 0 && level < words.size() && words[level] == ' ') {
            if (!sections.empty()) sections.back().end = at;
            sections.push_back({words.substr(level + 1), level, at, text.size()});
        }
        at = line + 1;
    }
    return sections;
}

std::string textOf(const Page& page) {
    std::ifstream in(page.file, std::ios::binary);
    if (!in) throw AgentRefusal("the page '" + page.name + "' could not be read");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string headingsOf(const std::vector<Section>& sections) {
    std::string list;
    for (const Section& section : sections) {
        if (section.level > 1) list += std::string(2 * (section.level - 2), ' ') + "- " + std::string(section.heading) + "\n";
    }
    return list;
}

// Without the way there, as links in the manual have it.
std::string pageName(std::string asked) {
    const std::filesystem::path path = std::filesystem::path(asked).lexically_normal();
    std::filesystem::path name;
    for (const std::filesystem::path& part : path) {
        if (part != ".." && !(name.empty() && part == FOLDER)) name /= part;
    }
    if (name.extension() == EXTENSION) name.replace_extension();
    return name.generic_string();
}

const Page& pageCalled(const std::vector<Page>& all, const std::string& asked) {
    const std::string name = pageName(asked);
    const auto page = std::find_if(all.begin(), all.end(), [&](const Page& one) { return one.name == name; });
    if (page != all.end()) return *page;
    std::string names;
    for (const Page& one : all) names += (names.empty() ? "" : ", ") + one.name;
    throw AgentRefusal("the manual has no page '" + asked + "'. Its pages are: " + names);
}

std::string sectionCalled(std::string_view text, const std::vector<Section>& sections, const std::string& asked) {
    const auto called = [&asked](const Section& one) {
        return one.heading.size() == asked.size() && matchesFilter(one.heading, asked);
    };
    const auto section = std::find_if(sections.begin(), sections.end(), called);
    if (section == sections.end()) {
        throw AgentRefusal("that page has no section '" + asked + "'. Its sections are:\n" + headingsOf(sections));
    }
    const auto next = std::find_if(section + 1, sections.end(), [&](const Section& one) { return one.level <= section->level; });
    const size_t end = next != sections.end() ? next->begin : text.size();
    return std::string(text.substr(section->begin, end - section->begin));
}

std::vector<std::string> wordsIn(const std::string& text) {
    std::istringstream in(text);
    std::vector<std::string> words;
    for (std::string word; in >> word;) words.push_back(word);
    return words;
}

size_t countIn(std::string_view text, const std::vector<std::string>& words) {
    const auto isIn = [text](const std::string& word) { return matchesFilter(text, word); };
    return static_cast<size_t>(std::count_if(words.begin(), words.end(), isIn));
}

// The first of those that hold the most of the words.
std::string bestLine(std::string_view text, const std::vector<std::string>& words) {
    std::string_view best;
    size_t most = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        const std::string_view line = text.substr(at, end - at);
        if (const size_t count = countIn(line, words); count > most) {
            most = count;
            best = line;
        }
        at = end + 1;
    }
    return std::string(best.substr(0, Utf8::fittingPrefix(best, LINE_SHOWN)));
}

} // namespace

std::string read(const std::string& page, const std::string& section) {
    const std::vector<Page> all = pages();
    const std::string text = textOf(pageCalled(all, page));
    const std::vector<Section> sections = sectionsOf(text);
    if (!section.empty()) return sectionCalled(text, sections, section);
    if (text.size() <= LONGEST_ANSWER) return text;

    const auto second = std::find_if(sections.begin(), sections.end(), [](const Section& one) { return one.level > 1; });
    const size_t end = second != sections.end() ? second->begin : text.size();
    return text.substr(0, end) + "This page is long. Ask for one of its sections:\n\n" + headingsOf(sections);
}

std::string search(const std::string& given) {
    const std::vector<std::string> words = wordsIn(given);
    if (words.empty()) throw AgentRefusal("'search' has no words");
    std::vector<std::pair<size_t, std::string>> found;  // With how many of the words are in the heading.
    for (const Page& page : pages()) {
        const std::string text = textOf(page);
        for (const Section& section : sectionsOf(text)) {
            const std::string_view whole = std::string_view(text).substr(section.begin, section.end - section.begin);
            if (countIn(whole, words) < words.size()) continue;
            const std::string_view body = whole.substr(std::min(whole.find('\n'), whole.size()));
            const std::string place = "page '" + page.name + "', section '" + std::string(section.heading) + "'";
            found.emplace_back(countIn(section.heading, words), place + ": " + bestLine(body, words) + "\n");
        }
    }
    if (found.empty()) return "No section has all of these words. Try fewer, or others.\n";
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

    const size_t shown = std::min(found.size(), MOST_FOUND);
    std::string out;
    for (size_t i = 0; i < shown; ++i) out += found[i].second;
    if (shown < found.size()) out += "And " + std::to_string(found.size() - shown) + " more: add a word.\n";
    return out;
}

} // namespace Vkm::Engine::AgentManual

// How UTF-8 is decoded, malformed bytes too, and how a codepoint is written.

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "base/utf8.h"

#include "harness/check.h"

using namespace Vkm::Engine;

namespace {

constexpr char32_t BAD = Utf8::REPLACEMENT;

struct Case {
    std::string_view      bytes;
    std::vector<char32_t> codepoints;
};

const Case CASES[] = {
    {"A", {U'A'}},
    {"\xC3\xA9", {0xE9}},
    {"\xE2\x82\xAC", {0x20AC}},
    {"\xF0\x9F\x98\x80", {0x1F600}},
    {"a\xC3\xA9z", {U'a', 0xE9, U'z'}},
    {"\xC0\xAF", {BAD, BAD}},                    // an overlong '/'
    {"\xE0\x80\xAF", {BAD, BAD, BAD}},           // the same in three bytes
    {"\xED\xA0\x80", {BAD, BAD, BAD}},           // a surrogate
    {"\xF4\x90\x80\x80", {BAD, BAD, BAD, BAD}},  // past U+10FFFF
    {"\xE2\x82", {BAD, BAD}},                    // cut short
    {"x\xF0\x9F\x98", {U'x', BAD, BAD, BAD}},    // cut short at the end
    {"\x80", {BAD}},                             // a continuation byte with no lead byte
    {"\xFF", {BAD}},                             // a byte that is never a lead byte
    {"\xC3" "A", {BAD, U'A'}},                   // a lead byte with no continuation after it
};

} // namespace

TEST("a walk decodes each sequence, takes a malformed byte as one replacement, and steps back the way it came") {
    for (const Case& c : CASES) {
        std::vector<char32_t>    decoded;
        std::vector<std::size_t> starts;
        for (std::size_t at = 0; at < c.bytes.size();) {
            starts.push_back(at);
            decoded.push_back(Utf8::next(c.bytes, at));
        }
        CHECK(decoded == c.codepoints);

        std::vector<std::size_t> back;
        for (std::size_t at = c.bytes.size(); at > 0;) {
            at = Utf8::previous(c.bytes, at);
            back.insert(back.begin(), at);
        }
        CHECK(back == starts);
    }
}

TEST("a codepoint is written as the bytes it decodes from, and one no text may hold as the replacement") {
    std::string text;
    for (const char32_t codepoint : {char32_t(U'A'), char32_t(0xE9), char32_t(0x20AC), char32_t(0x1F600)}) {
        Utf8::append(text, codepoint);
    }
    CHECK(text == "A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");

    std::string unwritable;
    Utf8::append(unwritable, 0xD800);
    Utf8::append(unwritable, 0x110000);
    CHECK(unwritable == "\xEF\xBF\xBD\xEF\xBF\xBD");
}

TEST("mending text leaves a replacement where each malformed byte was, and text that is UTF-8 as it is") {
    for (const Case& c : CASES) {
        std::string whole;
        for (const char32_t codepoint : c.codepoints) Utf8::append(whole, codepoint);
        CHECK(Utf8::mended(c.bytes) == whole);
        CHECK(Utf8::isValid(whole));
        const bool malformed = std::find(c.codepoints.begin(), c.codepoints.end(), BAD) != c.codepoints.end();
        CHECK(Utf8::isValid(c.bytes) == !malformed);
    }
}

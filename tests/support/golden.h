#pragma once

#include "layout/layout_state.h"
#include "layout/line_breaker.h"

#include <cstdint>
#include <string>
#include <string_view>

// Golden files: what layout gave for a page or some lines, as JSON in tests/golden that a person can check by
// eye. Lengths are in points with five decimals, which tell every Emu apart. What must match exactly, such as
// text ranges, is in strings.
namespace de::test::golden {

// The length without needless zeros, such as 12.5.
std::string points(Emu length);
// The text as a JSON string, with \t, \n and \u escapes for what one cannot see.
std::string quoted(std::u16string_view text);

// One line as a JSON object, on a row of its own for each part. `y` is where it is on the page. `content` may
// be null if the line has no text.
std::string toJson(const Line& line, Emu y, const InlineContent* content, const std::string& indent);
// The lines of a paragraph, one below the other.
std::string toJson(const ParagraphLayout& layout, const InlineContent& content);

// The pages, with the lines where they are on the page.
std::string toJson(const LayoutState& state);

// Compares with tests/golden/<name>.json, or writes that if the program runs with --update-golden. A number
// may differ by `tolerance`; all else must be the same.
void check(const std::string& name, const std::string& json, Emu tolerance = 0);
// The first difference between two such texts in words, or an empty text. Line ends of Windows do not count.
std::string difference(std::string_view expected, std::string_view actual, Emu tolerance);

// Runs the tests of the program. Understands --update-golden besides the options of Catch2.
int run(int argc, char** argv);

} // namespace de::test::golden

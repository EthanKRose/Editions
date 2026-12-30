#include "support/golden.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>

namespace de::test::golden {

namespace {

bool isUpdating = false;

const char* nameOf(TabLeader leader) {
    switch (leader) {
    case TabLeader::None:
        break;
    case TabLeader::Dot:
        return "dot";
    case TabLeader::Hyphen:
        return "hyphen";
    case TabLeader::Underscore:
        return "underscore";
    case TabLeader::MiddleDot:
        return "middleDot";
    case TabLeader::Heavy:
        return "heavy";
    }
    return "none";
}

bool isNumber(char c) { return (c >= '0' && c <= '9') || c == '.' || c == '-'; }

// Takes the next string, number or other character from the text.
std::string_view nextToken(std::string_view& text) {
    std::size_t length = 1;
    if (text.front() == '"') {
        while (length < text.size() && text[length] != '"')
            length += text[length] == '\\' ? 2 : 1;
        ++length;
    } else if (isNumber(text.front())) {
        while (length < text.size() && isNumber(text[length]))
            ++length;
    }
    const std::string_view result = text.substr(0, length);
    text.remove_prefix(std::min(length, text.size()));
    return result;
}

} // namespace

std::string points(Emu length) {
    // In hundred-thousandths, rounded; by integers, so that every compiler writes the same.
    const bool isNegative = length < 0;
    const auto size = isNegative ? std::uint64_t{0} - static_cast<std::uint64_t>(length)
                                 : static_cast<std::uint64_t>(length);
    constexpr std::uint64_t perPoint = emuPerPoint, parts = 100'000;
    std::uint64_t whole = size / perPoint;
    std::uint64_t rest = ((size % perPoint) * parts + perPoint / 2) / perPoint;
    whole += rest / parts;
    rest %= parts;
    std::string result = (isNegative ? "-" : "") + std::to_string(whole);
    if (rest > 0) {
        std::string digits = std::to_string(rest);
        digits.insert(0, 5 - digits.size(), '0');
        digits.erase(digits.find_last_not_of('0') + 1);
        result += '.' + digits;
    }
    return result;
}

std::string quoted(std::u16string_view text) {
    std::string result = "\"";
    const auto add = [&result](unsigned value) { result += static_cast<char>(value); };
    for (const char16_t c : text) {
        const unsigned unit = c;
        if (c == u'\t') {
            result += "\\t";
        } else if (c == u'\n') {
            result += "\\n";
        } else if (unit >= 0x20 && unit < 0x7F) {
            if (c == u'"' || c == u'\\')
                result += '\\';
            add(unit);
        } else if ((unit > 0xA0 && unit < 0x0300 && unit != 0xAD) || (unit >= 0x05D0 && unit < 0x0700)) {
            add(0xC0U | (unit >> 6U)); // Latin, Hebrew and Arabic letters as they are
            add(0x80U | (unit & 0x3FU));
        } else {
            constexpr std::string_view digits = "0123456789ABCDEF";
            result += "\\u";
            for (int shift = 12; shift >= 0; shift -= 4)
                result += digits[(unit >> static_cast<unsigned>(shift)) & 0xFU];
        }
    }
    return result + '"';
}

std::string toJson(const Line& line, Emu y, const InlineContent* content, const std::string& indent) {
    std::ostringstream out;
    out << indent << "{\"range\": \"" << line.begin << '-' << line.end << "\", \"y\": " << points(y)
        << ", \"height\": " << points(line.height) << ", \"baseline\": " << points(line.baseline)
        << (line.endsColumn ? ", \"endsColumn\": true"
            : line.endsPage ? ", \"endsPage\": true"
                            : "")
        << ", \"parts\": [";
    for (std::size_t i = 0; i < line.parts.size(); ++i) {
        const LinePart& part = line.parts[i];
        out << (i > 0 ? ",\n" : "\n") << indent << "  {\"x\": " << points(part.x)
            << ", \"width\": " << points(part.width);
        switch (part.kind) {
        case LinePart::Kind::Text:
            out << ", \"text\": "
                << quoted(std::u16string_view(content->text).substr(part.begin, part.end - part.begin));
            break;
        case LinePart::Kind::Tab:
            out << ", \"tab\": \"" << nameOf(part.leader) << '"';
            break;
        case LinePart::Kind::Object:
            out << ", \"object\": \"" << part.begin << '-' << part.end
                << "\", \"height\": " << points(part.height);
            break;
        case LinePart::Kind::Anchor:
            out << ", \"anchor\": \"" << part.begin << '-' << part.end << '"';
            break;
        case LinePart::Kind::Label:
            out << ", \"label\": true";
            if (part.leader != TabLeader::None)
                out << ", \"tab\": \"" << nameOf(part.leader) << '"';
            break;
        }
        out << '}';
    }
    out << "]}";
    return out.str();
}

std::string toJson(const ParagraphLayout& layout, const InlineContent& content) {
    std::string result = "[";
    Emu y = 0;
    for (const Ref<Line>& line : layout.lines) {
        result += result.size() > 1 ? ",\n" : "\n";
        result += toJson(*line, y, &content, "    ");
        y += line->height;
    }
    return result + ']';
}

std::string toJson(const LayoutState& state) {
    std::ostringstream out;
    for (std::size_t i = 0; i < state.pages.size(); ++i) {
        const PageLayout& page = *state.pages[i];
        const Rect& body = page.body.rect;
        const auto rect = [&out](const Rect& each) {
            out << '[' << points(each.x) << ", " << points(each.y) << ", " << points(each.width) << ", "
                << points(each.height) << ']';
        };
        // Only what differs from most, as also below.
        const auto addKind = [&out](RegionKind region, bool isRepeated) {
            if (region != RegionKind::Body)
                out << ", \"region\": \""
                    << (region == RegionKind::Header ? "header"
                        : region == RegionKind::Note ? "note"
                                                     : "footer")
                    << '"';
            out << (isRepeated ? ", \"repeated\": true" : "");
        };
        out << (i > 0 ? ",\n" : "[\n") << "{\"page\": " << i + 1 << ", \"width\": " << points(page.width)
            << ", \"height\": " << points(page.height) << ", \"body\": [" << points(body.x) << ", "
            << points(body.y) << ", " << points(body.width) << ", " << points(body.height) << ']';
        if (page.columns.size() > 1) {
            out << ", \"columns\": [";
            for (std::size_t j = 0; j < page.columns.size(); ++j) {
                out << (j == 0 ? "" : page.columns[j].band == page.columns[j - 1].band ? ", " : ",  ");
                rect(page.columns[j].rect);
            }
            out << ']';
        }
        for (const Region* region : {&page.header, &page.footer})
            if (region->story != StoryId{}) {
                out << (region == &page.header ? ", \"header\": " : ", \"footer\": ");
                rect(region->rect);
            }
        out << ", \"blocks\": [";
        for (std::size_t j = 0; j < page.items.size(); ++j) {
            const PlacedFragment& placed = page.items[j];
            const Point origin = placed.origin;
            const Ref<Fragment>& fragment = placed.fragment;
            out << (j > 0 ? ",\n" : "\n") << "  {\"block\": \"" << fragment->block.value
                << "\", \"x\": " << points(origin.x);
            addKind(placed.region, placed.isRepeated);
            if (const std::optional<ParagraphBox>& box = fragment->box) {
                out << ", \"box\": [" << points(origin.x + box->rect.x) << ", "
                    << points(origin.y + box->rect.y) << ", " << points(box->rect.width) << ", "
                    << points(box->rect.height) << "], \"borders\": \"";
                const auto add = [&](const Border& border, const char* name) {
                    out << (border.style != BorderStyle::None ? name : "");
                };
                add(box->top, box->goesOn ? "between " : "top ");
                add(box->bottom, "bottom ");
                add(box->left, "left ");
                add(box->right, "right ");
                out << '"';
            }
            out << ", \"lines\": [";
            for (std::size_t k = 0; k < fragment->lines.size(); ++k)
                out << (k > 0 ? ",\n" : "\n")
                    << toJson(*fragment->lines[k].line, origin.y + fragment->lines[k].y,
                              fragment->content.get(), "    ");
            out << "]}";
        }
        out << ']';
        if (!page.cells.empty()) {
            out << ",\n  \"cells\": [";
            for (std::size_t j = 0; j < page.cells.size(); ++j) {
                const CellBox& cell = page.cells[j];
                out << (j > 0 ? ",\n" : "\n") << "    {\"table\": \"" << cell.table.value
                    << "\", \"row\": " << cell.row << ", \"column\": " << cell.column << ", \"rect\": ";
                rect(cell.rect);
                addKind(cell.region, cell.isRepeated);
                out << (cell.shading == Shading() ? "" : ", \"shaded\": true") << '}';
            }
            out << ']';
        }
        if (!page.floats.empty()) {
            out << ",\n  \"floats\": [";
            for (std::size_t j = 0; j < page.floats.size(); ++j) {
                const PlacedFloat& each = page.floats[j];
                out << (j > 0 ? ",\n" : "\n") << "    {\"block\": \"" << each.id.block.value
                    << "\", \"anchor\": " << each.id.offset << ", \"rect\": ";
                rect(each.rect);
                addKind(each.region, each.isRepeated);
                out << '}';
            }
            out << ']';
        }
        if (!page.lines.empty()) {
            out << ",\n  \"lines\": [";
            for (std::size_t j = 0; j < page.lines.size(); ++j) {
                out << (j > 0 ? ", " : "");
                rect(page.lines[j].rect);
            }
            out << ']';
        }
        out << '}';
    }
    out << "\n]\n";
    return out.str();
}

std::string difference(std::string_view expected, std::string_view actual, Emu tolerance) {
    std::size_t row = 1;
    const auto at = [](std::size_t number) { return "row " + std::to_string(number) + ": "; };
    const auto skipReturns = [](std::string_view& text) {
        while (!text.empty() && text.front() == '\r')
            text.remove_prefix(1);
    };
    for (;;) {
        skipReturns(expected);
        skipReturns(actual);
        if (expected.empty() || actual.empty())
            return expected.empty() && actual.empty() ? std::string() : at(row) + "one text ends";
        const std::string wanted(nextToken(expected)), found(nextToken(actual));
        row += wanted == "\n" ? 1U : 0U;
        if (wanted == found)
            continue;
        if (isNumber(wanted.front()) && isNumber(found.front())) {
            const double apart = std::strtod(wanted.c_str(), nullptr) - std::strtod(found.c_str(), nullptr);
            if (std::max(apart, -apart) <= toPoints(tolerance))
                continue;
        }
        return at(row).append(found).append(" instead of ").append(wanted);
    }
}

void check(const std::string& name, const std::string& json, Emu tolerance) {
    const std::string path = std::string(DE_GOLDEN_DIR "/") + name + ".json";
    if (isUpdating) {
        std::ofstream file(path, std::ios::binary);
        file << json;
        file.close();
        REQUIRE(file.good());
        return;
    }
    std::ifstream file(path, std::ios::binary);
    INFO("golden file " << path << ", written by --update-golden");
    REQUIRE(file.good());
    const std::string expected{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    INFO("this run gave:\n" << json);
    CHECK(difference(expected, json, tolerance) == "");
}

int run(int argc, char** argv) {
    Catch::Session session;
    session.cli(session.cli() | Catch::Clara::Opt(isUpdating)["--update-golden"](
                                    "write the golden files instead of comparing with them"));
    const int error = session.applyCommandLine(argc, argv);
    return error != 0 ? error : session.run();
}

} // namespace de::test::golden

#include "io/rtf/rtf_table_writer.h"

#include "core/style/shown_border.h"
#include "io/rtf/rtf_state.h"

#include <algorithm>
#include <array>
#include <utility>

namespace de {

namespace {

constexpr int narrowest = 15; // of a column, which the reader still tells from the next one
constexpr Emu widest = Emu{22} * 72 * emuPerPoint; // of a cell, or a page

int twipsOf(Emu length) {
    return static_cast<int>((std::clamp(length, -widest, widest) + (length < 0 ? -1 : 1) * emuPerTwip / 2) /
                            emuPerTwip);
}

std::string width(const std::optional<TableWidth>& width, const std::string& kind, const std::string& word) {
    if (!width || width->value <= 0)
        return {};
    if (width->kind == WidthKind::Length)
        return rtfWord(kind, 3) + rtfWord(word, twipsOf(width->value));
    if (width->kind == WidthKind::Percent)
        return rtfWord(kind, 2) + rtfWord(word, std::min(width->value, std::int64_t{22} * 1440));
    return {};
}

} // namespace

RtfTableWriter::RtfTableWriter(const Table& table, ShownDocument& shown, RtfLookWriter& looks)
    : table_(table), shown_(shown), looks_(looks),
      look_(shown.styles().table(shown.document(), table.props)) {
    std::uint64_t columns = table.grid.size();
    for (const Ref<Row>& each : table.rows)
        if (!each->cells.empty())
            columns = std::max(columns, placesOf(*each).back().end());
    std::vector<Emu> widths = ColumnWidths(table.grid).all();
    widths.resize(static_cast<std::size_t>(columns), fromPoints(72)); // no more than the model allows
    indent_ = twipsOf(look_.indent.value_or(0));
    // As the reader has it: an edge is not farther away than this, but no column is narrower than the least.
    const int farthest = rtfFarthestEdge - indent_;
    if (const Emu total = ColumnWidths(widths).total();
        total > (farthest + static_cast<Emu>(columns) * narrowest) * emuPerTwip)
        widths = scaledTo(widths, 3 * widest);
    edges_.push_back(0);
    Emu sum = 0;
    for (const Emu each : widths) {
        sum += each;
        const int end = static_cast<int>(std::min((sum + emuPerTwip / 2) / emuPerTwip, Emu{farthest}));
        edges_.push_back(std::max(end, edges_.back() + narrowest));
    }
    if (table.props->style)
        shown_.lose(u"styles of tables, but not how they look");
    if (look_.cellSpacing.value_or(0) != 0)
        shown_.lose(u"space between cells");
}

int RtfTableWriter::edge(std::uint64_t column) const {
    return indent_ + edges_[std::min(static_cast<std::size_t>(column), edges_.size() - 1)];
}

RtfTableWriter::Line RtfTableWriter::lineOf(std::size_t index) {
    if (index >= table_.rows.size())
        return {};
    const Row& row = *table_.rows[index];
    Line result{placesOf(row), {}};
    for (std::uint32_t i = 0; i < row.cells.size(); ++i)
        result.looks.push_back(shown_.styles().cell(shown_.document(), row.cells[i]->props,
                                                    placeOf(table_, static_cast<std::uint32_t>(index), i)));
    return result;
}

// A line of the table is there only if the cell on the other side does not say otherwise.
Border RtfTableWriter::borderOf(std::size_t cell, Side side) const {
    const CellProps& look = line_.looks[cell];
    const Row& row = *table_.rows[lineAt_.value_or(0)];
    if (side == Side::Start || side == Side::End) {
        const bool isStart = side == Side::Start;
        const bool isOuter = cell == (isStart ? 0 : line_.looks.size() - 1);
        const BorderSide own = sideDown(look_, *row.cells[cell]->props, look, isStart, isOuter);
        if (own.isOfCell || isOuter || own.border.style == BorderStyle::None)
            return own.border;
        const std::size_t next = isStart ? cell - 1 : cell + 1;
        const BorderSide other = sideDown(look_, *row.cells[next]->props, line_.looks[next], !isStart, false);
        return other.isOfCell ? other.border : own.border;
    }
    const bool isTop = side == Side::Top;
    const Line& there = isTop ? above_ : below_;
    const auto next = std::ranges::find_if(there.places, [&](const Place& each) {
        return each.column < line_.places[cell].end() && line_.places[cell].column < each.end();
    });
    const bool isOuter = next == there.places.end();
    const BorderSide own = sideAcross(look_, look, isTop, isOuter);
    if (isOuter)
        return own.border;
    const CellProps& other = there.looks[static_cast<std::size_t>(next - there.places.begin())];
    if ((isTop ? look : other).verticalMerge == VerticalMerge::Continue)
        return {}; // inside of one cell
    const BorderSide opposite = sideAcross(look_, other, !isTop, false);
    const bool isReplaced = !own.isOfCell && own.border.style != BorderStyle::None && opposite.isOfCell;
    return isReplaced ? opposite.border : own.border;
}

std::string RtfTableWriter::cell(std::size_t index, const Cell& cell) {
    const CellProps& look = line_.looks[index];
    const bool isRightToLeft = look_.rightToLeft.value_or(false);
    std::string result;
    if (cell.props->verticalMerge)
        result += *cell.props->verticalMerge == VerticalMerge::Start ? "\\clvmgf" : "\\clvmrg";
    const VerticalAlignment vertical = look.verticalAlignment.value_or(VerticalAlignment::Top);
    result += vertical == VerticalAlignment::Center   ? "\\clvertalc"
              : vertical == VerticalAlignment::Bottom ? "\\clvertalb"
                                                      : "\\clvertalt";
    for (const auto& [side, word] : {std::pair(Side::Top, "\\clbrdrt"), std::pair(Side::Bottom, "\\clbrdrb"),
                                     std::pair(Side::Start, isRightToLeft ? "\\clbrdrr" : "\\clbrdrl"),
                                     std::pair(Side::End, isRightToLeft ? "\\clbrdrl" : "\\clbrdrr")})
        result += word + looks_.border(borderOf(index, side));
    Shading shade = look.shading.value_or(Shading{});
    if (shade == Shading{})
        shade = look_.shading.value_or(Shading{});
    if (shade != Shading{})
        result += looks_.shading(shade, "clshdng", "clcfpat", "clcbpat");
    result += width(look.width, "clftsWidth", "clwWidth");
    const auto margin = [&](const std::optional<Emu>& own, const std::optional<Emu>& table,
                            const char* side) {
        if (own && own != table)
            result +=
                rtfWord(std::string("clpad") + side, std::max(twipsOf(*own), 0)) + "\\clpadf" + side + "3";
    };
    margin(look.marginTop, look_.marginTop, "t");
    margin(look.marginBottom, look_.marginBottom, "b");
    margin(look.marginStart, look_.marginStart, isRightToLeft ? "r" : "l");
    margin(look.marginEnd, look_.marginEnd, isRightToLeft ? "l" : "r");
    if (look.noWrap.value_or(false))
        result += "\\clNoWrap";
    return result + rtfWord("cellx", edge(line_.places[index].end())) + "\n";
}

std::string RtfTableWriter::row(std::size_t index) {
    if (index > 0 && lineAt_ == index - 1) {
        above_ = std::move(line_);
        line_ = std::move(below_);
    } else {
        above_ = index > 0 ? lineOf(index - 1) : Line();
        line_ = lineOf(index);
    }
    below_ = lineOf(index + 1);
    lineAt_ = index;

    const Row& row = *table_.rows[index];
    const RowProps look = shown_.styles().row(shown_.document(), row.props,
                                              placeOf(table_, static_cast<std::uint32_t>(index), 0));
    const bool isRightToLeft = look_.rightToLeft.value_or(false);
    std::string result = "\\trowd" + rtfWord("irow", static_cast<std::int64_t>(index));
    if (index + 1 == table_.rows.size())
        result += "\\lastrow";
    if (isRightToLeft)
        result += "\\rtlrow";
    const Alignment side = look_.alignment.value_or(Alignment::Start);
    result += side == Alignment::Center ? "\\trqc" : side == Alignment::End ? "\\trqr" : "\\trql";
    // For programs that know only this one, the usual margin.
    const int start = std::max(twipsOf(look_.marginStart.value_or(0)), 0);
    const int end = std::max(twipsOf(look_.marginEnd.value_or(0)), 0);
    result += rtfWord("trgaph", (start + end) / 2) + rtfWord("trleft", edge(line_.places.front().column));
    if (const Emu most = look.height.value_or(0);
        most > 0 && look.heightRule.value_or(HeightRule::AtLeast) != HeightRule::Auto) {
        const int height = std::max(twipsOf(most), 1);
        result += rtfWord("trrh", look.heightRule == HeightRule::Exactly ? -height : height);
    }
    if (look.repeatAsHeader.value_or(false))
        result += "\\trhdr";
    if (look.cantSplit.value_or(false))
        result += "\\trkeep";
    result += rtfWord("trautofit", look_.fixedLayout.value_or(false) ? 0 : 1);
    result += width(look_.width, "trftsWidth", "trwWidth");
    const std::array<std::pair<const char*, int>, 4> margins{{
        {"t", std::max(twipsOf(look_.marginTop.value_or(0)), 0)},
        {"b", std::max(twipsOf(look_.marginBottom.value_or(0)), 0)},
        {isRightToLeft ? "r" : "l", start},
        {isRightToLeft ? "l" : "r", end},
    }};
    for (const auto& [name, margin] : margins)
        result += rtfWord(std::string("trpadd") + name, margin) + "\\trpaddf" + name + "3";
    const std::array<std::pair<const char*, const std::optional<Border>*>, 6> borders{{
        {"\\trbrdrt", &look_.borderTop},
        {"\\trbrdrb", &look_.borderBottom},
        {isRightToLeft ? "\\trbrdrr" : "\\trbrdrl", &look_.borderStart},
        {isRightToLeft ? "\\trbrdrl" : "\\trbrdrr", &look_.borderEnd},
        {"\\trbrdrh", &look_.borderInsideH},
        {"\\trbrdrv", &look_.borderInsideV},
    }};
    for (const auto& [word, border] : borders)
        if (*border && (*border)->style != BorderStyle::None)
            result += word + looks_.border(**border);
    result += '\n';
    for (std::size_t i = 0; i < row.cells.size(); ++i)
        result += cell(i, *row.cells[i]);
    return result;
}

} // namespace de

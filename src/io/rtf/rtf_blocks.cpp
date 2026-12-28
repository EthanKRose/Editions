#include "io/rtf/rtf_blocks.h"

#include "core/commands/tables.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

namespace de {

namespace {

constexpr int inch = 1440;
constexpr int nearEdges = 10;     // twips: edges of cells so near to each other are one
constexpr int narrowestCell = 15; // more than that

template <class T> Ref<T> share(T value) { return std::make_shared<const T>(std::move(value)); }

bool isHigh(char16_t unit) { return unit >= 0xD800 && unit < 0xDC00; }
bool isLow(char16_t unit) { return unit >= 0xDC00 && unit < 0xE000; }

bool isBlank(const std::vector<Block>& blocks) {
    const auto* const only = blocks.size() == 1 ? std::get_if<Ref<Paragraph>>(&blocks.front()) : nullptr;
    return blocks.empty() || (only != nullptr && (*only)->text.empty());
}

// The column that begins at the edge, or the last one before.
std::uint32_t columnAt(const std::vector<int>& edges, int edge) {
    return static_cast<std::uint32_t>(std::ranges::upper_bound(edges, edge) - edges.begin() - 1);
}

} // namespace

BlockId RtfBlocks::newId() {
    if (ids_ == limits_.document.blocks)
        throw RtfStopped{tooMany("paragraphs, tables, rows and cells", limits_.document.blocks)};
    return {++ids_};
}

void RtfBlocks::countInline() {
    if (++inlines_ > limits_.document.inlines)
        throw RtfStopped{tooMany("pieces of text", limits_.document.inlines)};
}

// ---- Content of a paragraph ------------------------------------------------------------------------------

std::size_t RtfBlocks::addLink(Link link) {
    budget_.spend(sizeof(Link) + (link.url.size() + link.anchor.size() + link.tooltip.size()) * 2);
    links_.push_back(share(std::move(link)));
    return links_.size();
}

// The last run goes to the end of the text, or a new one if it looks another way.
void RtfBlocks::addRun(const RtfLook& look, std::size_t link) {
    const auto end = static_cast<std::uint32_t>(text_.size());
    if (!runs_.empty() && runs_.back().link == link && *looks_[runs_.back().look] == look) {
        runs_.back().end = end;
        return;
    }
    countInline();
    auto known = lookNumbers_.find(look);
    if (known == lookNumbers_.end()) {
        budget_.spend(2 * sizeof(RtfLook));
        known = lookNumbers_.emplace(look, static_cast<std::uint32_t>(looks_.size())).first;
        looks_.push_back(&known->first);
    }
    runs_.push_back({end, known->second, link});
}

void RtfBlocks::add(std::u16string_view text, const RtfLook& look, std::size_t link) {
    if (!text.empty() && isLow(text.front()) && !text_.empty() && isHigh(text_.back())) {
        text_ += text.front(); // no run ends inside of a character
        runs_.back().end = static_cast<std::uint32_t>(text_.size());
        text.remove_prefix(1);
    }
    if (text.empty())
        return;
    hasAnything_ = hasAnything_ || text.find_first_not_of(u" \t\n\u00A0") != std::u16string_view::npos;
    const std::size_t start = text_.size();
    text_ += text;
    std::replace(text_.begin() + static_cast<std::ptrdiff_t>(start), text_.end(), objectCharacter, u'\uFFFD');
    addRun(look, link);
}

void RtfBlocks::add(InlineObject object, const RtfLook& look, std::size_t link) {
    countInline();
    hasAnything_ = true;
    objectPlaces_.push_back(text_.size());
    objects_.push_back(std::move(object));
    text_ += objectCharacter;
    addRun(look, link);
}

void RtfBlocks::setLabel(std::u16string text, const RtfLook& look) {
    label_ = std::move(text);
    labelLook_ = look;
}

void RtfBlocks::putLabelIn() {
    const std::u16string rest = std::exchange(text_, {});
    const std::vector<RawRun> runs = std::exchange(runs_, {});
    add(label_, labelLook_, 0);
    const std::size_t length = text_.size();
    text_ += rest;
    for (RawRun run : runs) {
        run.end += static_cast<std::uint32_t>(length);
        runs_.push_back(run);
    }
    for (std::size_t& each : objectPlaces_)
        each += length;
}

void RtfBlocks::endParagraph(const RtfParagraph& said, const RtfLook& mark, NumId oldList, bool isInTable) {
    const bool isListed = oldList != NumId{} || definitions_.hasList(said.list);
    if (!label_.empty() && !isListed)
        putLabelIn();
    label_.clear();

    Paragraph result;
    result.id = newId();
    result.text = legalText(text_);
    for (const std::size_t place : objectPlaces_)
        result.text[place] = objectCharacter;
    result.objects = std::exchange(objects_, {});
    for (const RawRun& each : runs_) {
        Run run;
        run.end = each.end;
        run.props = definitions_.run(*looks_[each.look], said.style);
        if (each.link > 0)
            run.link = links_[each.link - 1];
        if (!result.runs.empty() && sameAttributes(result.runs.back(), run))
            result.runs.back().end = run.end;
        else
            result.runs.push_back(std::move(run));
    }
    result.props = definitions_.paragraph(said, oldList);
    result.mark.props = definitions_.run(mark, said.style);
    text_.clear();
    runs_.clear();
    objectPlaces_.clear();
    (isInTable ? cell_ : blocks_).emplace_back(share(std::move(result)));
}

// ---- Tables ----------------------------------------------------------------------------------------------

void RtfBlocks::endCell(const RtfParagraph& said, const RtfLook& mark, NumId oldList) {
    endParagraph(said, mark, oldList, true);
    cells_.push_back(std::exchange(cell_, {}));
}

void RtfBlocks::endRow(const RtfRowFormat& format) {
    if (cells_.empty())
        return;
    const std::size_t bytes = sizeof(RawRow) + cells_.size() * sizeof(RawCell);
    budget_.spend(bytes);
    tableBytes_ += bytes;
    RawRow row;
    row.format = static_cast<const RtfRowLook&>(format); // not the cells, which may be a thousand
    int edge = format.left;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        RawCell cell;
        const bool isKnown = i < format.cells.size();
        if (isKnown)
            cell.format = format.cells[i];
        cell.start = edge;
        edge = std::max(isKnown ? cell.format.end : std::min(edge + inch, rtfFarthestEdge),
                        edge + narrowestCell);
        cell.format.end = edge;
        cell.blocks = std::move(cells_[i]);
        if (cell.format.continuesColumns && !row.cells.empty()) {
            RawCell& before = row.cells.back();
            before.format.end = edge;
            if (!isBlank(cell.blocks))
                before.blocks.insert(before.blocks.end(), cell.blocks.begin(), cell.blocks.end());
            continue;
        }
        row.cells.push_back(std::move(cell));
    }
    cells_.clear();
    rows_.push_back(std::move(row));
}

TableProps RtfBlocks::tableProps(const RtfRowLook& format) const {
    TableProps result;
    const auto margin = [&](std::size_t side, int otherwise) {
        return fromTwips(format.margins[side] >= 0 ? format.margins[side] : otherwise);
    };
    result.marginTop = margin(0, 0);
    result.marginBottom = margin(1, 0);
    result.marginStart = margin(format.isRightToLeft ? 3 : 2, format.gap);
    result.marginEnd = margin(format.isRightToLeft ? 2 : 3, format.gap);
    if (format.widthKind == 3)
        result.width = TableWidth{WidthKind::Length, fromTwips(format.width)};
    else if (format.widthKind == 2)
        result.width = TableWidth{WidthKind::Percent, format.width};
    if (format.alignment != Alignment::Start)
        result.alignment = format.alignment;
    result.fixedLayout = !format.fitsContent;
    if (format.isRightToLeft)
        result.rightToLeft = true;
    const std::array places{
        &TableProps::borderTop,
        &TableProps::borderBottom,
        format.isRightToLeft ? &TableProps::borderEnd : &TableProps::borderStart,
        format.isRightToLeft ? &TableProps::borderStart : &TableProps::borderEnd,
        &TableProps::borderInsideH,
        &TableProps::borderInsideV,
    };
    for (std::size_t i = 0; i < places.size(); ++i)
        if (format.hasBorder[i] && format.borders[i].style != BorderStyle::None)
            result.*places[i] = definitions_.border(format.borders[i]);
    return result;
}

CellProps RtfBlocks::cellProps(const RtfCellFormat& format, const RtfRowLook& row,
                               const TableProps& table) const {
    CellProps result;
    const bool isRightToLeft = row.isRightToLeft;
    const std::size_t start = isRightToLeft ? 3 : 2, end = isRightToLeft ? 2 : 3;
    struct Side {
        std::optional<Border> CellProps::* border;
        std::optional<Border> TableProps::* outer;
        std::optional<Border> TableProps::* inner;
        std::optional<Emu> CellProps::* margin;
        std::optional<Emu> TableProps::* tableMargin;
        std::size_t index;
    };
    using C = CellProps;
    using T = TableProps;
    for (const Side& side :
         {Side{&C::borderTop, &T::borderTop, &T::borderInsideH, &C::marginTop, &T::marginTop, 0},
          Side{&C::borderBottom, &T::borderBottom, &T::borderInsideH, &C::marginBottom, &T::marginBottom, 1},
          Side{&C::borderStart, &T::borderStart, &T::borderInsideV, &C::marginStart, &T::marginStart, start},
          Side{&C::borderEnd, &T::borderEnd, &T::borderInsideV, &C::marginEnd, &T::marginEnd, end}}) {
        const Border border = definitions_.border(format.borders[side.index]);
        const bool saysMore = border.style != BorderStyle::None || table.*side.outer || table.*side.inner;
        if (format.hasBorder[side.index] && saysMore)
            result.*side.border = border;
        if (format.margins[side.index] >= 0 &&
            fromTwips(format.margins[side.index]) != table.*side.tableMargin)
            result.*side.margin = fromTwips(format.margins[side.index]);
    }
    if (format.shade != RtfShade{})
        result.shading = definitions_.shading(format.shade);
    if (format.vertical != VerticalAlignment::Top)
        result.verticalAlignment = format.vertical;
    if (format.widthKind == 3)
        result.width = TableWidth{WidthKind::Length, fromTwips(format.width)};
    else if (format.widthKind == 2)
        result.width = TableWidth{WidthKind::Percent, format.width};
    if (format.startsRows)
        result.verticalMerge = VerticalMerge::Start;
    if (format.continuesRows)
        result.verticalMerge = VerticalMerge::Continue;
    if (format.noWrap)
        result.noWrap = true;
    return result;
}

Ref<Row> RtfBlocks::rowOf(RawRow& raw, const std::vector<int>& edges, const TableProps& table) {
    Row result;
    result.id = newId();
    RowProps props;
    const std::uint32_t before = columnAt(edges, raw.cells.front().start);
    const auto after =
        static_cast<std::uint32_t>(edges.size()) - 1 - columnAt(edges, raw.cells.back().format.end);
    if (before > 0)
        props.gridBefore = before;
    if (after > 0)
        props.gridAfter = after;
    if (raw.format.height != 0) {
        const int height = raw.format.height;
        props.height = fromTwips(height < 0 ? -height : height);
        props.heightRule = height < 0 ? HeightRule::Exactly : HeightRule::AtLeast;
    }
    if (raw.format.isHeader)
        props.repeatAsHeader = true;
    if (raw.format.isKept)
        props.cantSplit = true;
    if (props != RowProps{})
        result.props = share(std::move(props));

    std::vector<Ref<CellProps>> all;
    for (RawCell& each : raw.cells) {
        Cell cell;
        cell.id = newId();
        CellProps look = cellProps(each.format, raw.format, table);
        if (const std::uint32_t span = columnAt(edges, each.format.end) - columnAt(edges, each.start);
            span > 1)
            look.gridSpan = span;
        const Ref<CellProps> above =
            all.size() < cellsAbove_.size() ? cellsAbove_[all.size()] : emptyOf<CellProps>();
        if (look == *above) {
            cell.props = above;
        } else {
            budget_.spend(sizeof(CellProps));
            cell.props = share(std::move(look));
        }
        all.push_back(cell.props);
        cell.children = BlockList(each.blocks);
        result.cells.push_back(share(std::move(cell)));
    }
    cellsAbove_ = std::move(all);
    return share(std::move(result));
}

void RtfBlocks::endTable(const RtfRowFormat& format) {
    if (!cell_.empty())
        cells_.push_back(std::exchange(cell_, {}));
    endRow(format);
    if (rows_.empty())
        return;
    std::vector<int> all;
    for (const RawRow& row : rows_) {
        all.push_back(row.cells.front().start);
        for (const RawCell& cell : row.cells)
            all.push_back(cell.format.end);
    }
    std::ranges::sort(all);
    std::vector<int> edges;
    for (const int each : all)
        if (edges.empty() || each > edges.back() + nearEdges)
            edges.push_back(each);
    if (edges.size() - 1 > limits_.document.tableColumns)
        throw RtfStopped{tooMany("columns of a table", limits_.document.tableColumns)};

    Table result;
    result.id = newId();
    TableProps props = tableProps(rows_.front().format);
    if (edges.front() != 0)
        props.indent = fromTwips(edges.front());
    for (std::size_t i = 1; i < edges.size(); ++i)
        result.grid.push_back(fromTwips(edges[i] - edges[i - 1]));
    budget_.spend(sizeof(Table) + sizeof(TableProps));
    for (RawRow& each : rows_)
        result.rows.push_back(rowOf(each, edges, props));
    result.props = share(std::move(props));
    rows_.clear();
    cellsAbove_.clear();
    budget_.spent -= std::exchange(tableBytes_, 0);
    blocks_.emplace_back(repairTable(share(std::move(result))));
}

} // namespace de

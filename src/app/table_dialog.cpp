#include "app/table_dialog.h"

#include "app/borders_page.h"
#include "app/number_text.h"
#include "app/one_step.h"
#include "core/base/document_limits.h"
#include "core/commands/table_grid.h"
#include "layout/region.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <utility>

namespace de {

namespace {

Emu sumOf(const std::vector<Emu>& widths) { return std::accumulate(widths.begin(), widths.end(), Emu{0}); }

// In the unit of the user, up to the widest page.
NumberField* lengthField(const QString& name, Emu least, std::optional<Emu> now) {
    const double unit = usualUnit().emu;
    return new NumberField(name, static_cast<double>(least) / unit, static_cast<double>(maxLength) / unit,
                           0.25, now ? std::optional(static_cast<double>(*now) / unit) : std::nullopt);
}
std::optional<Emu> lengthOf(const NumberField& field) {
    const std::optional<double> length = field.changed();
    return length ? std::optional<Emu>(std::llround(*length * usualUnit().emu)) : std::nullopt;
}

QFormLayout* formIn(QWidget* page) {
    auto* form = new QFormLayout(page);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return form;
}

} // namespace

TableDialog::TableDialog(const EditContext& context, const TableArea& area, std::vector<Emu> columns,
                         QWidget* parent)
    : FieldDialog(tr("Table Properties"), parent), area_(area),
      look_(tableLookOf(context).value_or(TableAreaLook())),
      isRightToLeft_(look_.table.rightToLeft.value_or(false)), columns_(std::move(columns)),
      least_(leastColumnWidths(context.document, *area.table)) {
    auto* parts = new QTabWidget;
    parts->setAccessibleName(tr("Parts"));
    parts->addTab(makeTable(), tr("Table"));
    parts->addTab(makeRows(), tr("Rows"));
    parts->addTab(makeCells(), tr("Cells"));
    borders_ = makeBorders(bordersOf(context));
    parts->addTab(borders_, tr("Borders"));
    column().addWidget(parts);
    addButtons();
    watchFields();
    width_->setFocus();
}

QWidget* TableDialog::makeTable() {
    auto* page = new QWidget;
    QFormLayout* form = formIn(page);
    const Emu all = sumOf(columns_);
    double least = 0; // all columns shrink in proportion, until the first one has no room left
    for (std::size_t i = 0; i < columns_.size(); ++i)
        least = std::max(least, static_cast<double>(least_[i]) * static_cast<double>(all) /
                                    static_cast<double>(std::max<Emu>(columns_[i], 1)));
    const auto most = static_cast<double>(maxLength);
    width_ = lengthField(tr("Table width"), static_cast<Emu>(std::ceil(std::min(least, most))), all);
    form->addRow(tr("&Width (%1):").arg(usualUnit().name), width_);
    std::optional<int> side;
    if (look_.table.alignment)
        side = look_.table.alignment == Alignment::Center                    ? 1
               : (look_.table.alignment == Alignment::End) != isRightToLeft_ ? 2
                                                                             : 0;
    alignment_ = new ChoiceBox(tr("Table alignment"), {tr("Left"), tr("Center"), tr("Right")}, side);
    form->addRow(tr("&Alignment:"), alignment_);
    return page;
}

QWidget* TableDialog::makeRows() {
    auto* page = new QWidget;
    QFormLayout* form = formIn(page);
    const RowProps& row = look_.row;
    rule_ = new ValueBox<HeightRule>(tr("Row height"),
                                     {{tr("Automatic"), HeightRule::Auto},
                                      {tr("At least"), HeightRule::AtLeast},
                                      {tr("Exactly"), HeightRule::Exactly}},
                                     row.heightRule);
    height_ = lengthField(tr("Row height value"), fromPoints(1), row.height);
    const auto enable = [this] {
        height_->setEnabled(rule_->value() && rule_->value() != HeightRule::Auto);
        if (height_->isEnabled() && !height_->number())
            height_->setText(numberText(1));
    };
    auto* line = new QHBoxLayout;
    line->addWidget(rule_, 1);
    line->addWidget(height_);
    line->addWidget(new QLabel(usualUnit().name));
    auto* label = new QLabel(tr("&Height:"));
    label->setBuddy(rule_);
    form->addRow(label, line);
    height_->setEnabled(row.heightRule && row.heightRule != HeightRule::Auto);
    connect(rule_, &QComboBox::currentIndexChanged, this, enable);
    splits_ = new CheckField(tr("A row may be &split between two pages"),
                             row.cantSplit ? std::optional(!*row.cantSplit) : std::nullopt);
    repeats_ = new CheckField(tr("&Repeat as header on each page"), row.repeatAsHeader);
    // Only the first rows of a table can be its header.
    repeats_->setEnabled(area_.firstRow == 0 || row.repeatAsHeader != false);
    form->addRow(splits_);
    form->addRow(repeats_);
    return page;
}

QWidget* TableDialog::makeCells() {
    auto* page = new QWidget;
    QFormLayout* form = formIn(page);
    const auto at = [](const std::vector<Emu>& list, std::size_t index) {
        return list.begin() + static_cast<std::ptrdiff_t>(index);
    };
    const auto first = at(columns_, area_.firstColumn), end = at(columns_, area_.endColumn);
    const bool isSame = first != end && std::all_of(first, end, [&](Emu each) { return each == *first; });
    const Emu least =
        first == end ? 1 : *std::max_element(at(least_, area_.firstColumn), at(least_, area_.endColumn));
    columnWidth_ = lengthField(tr("Column width"), std::min(least, maxLength),
                               isSame ? std::optional(*first) : std::nullopt);
    form->addRow(tr("&Width of the columns (%1):").arg(usualUnit().name), columnWidth_);
    vertical_ = new ValueBox<VerticalAlignment>(tr("Vertical alignment"),
                                                {{tr("Top"), VerticalAlignment::Top},
                                                 {tr("Middle"), VerticalAlignment::Center},
                                                 {tr("Bottom"), VerticalAlignment::Bottom}},
                                                look_.cell.verticalAlignment);
    form->addRow(tr("&Text in the cells:"), vertical_);
    return page;
}

BordersPage* TableDialog::makeBorders(const AreaBorders& now) {
    const bool hasRows = area_.endRow - area_.firstRow > 1 && !area_.isOneCell;
    const bool hasColumns = area_.endColumn - area_.firstColumn > 1 && !area_.isOneCell;
    // In the order of lines().
    return new BordersPage({{tr("&Above"), now.top},
                            {tr("&Below"), now.bottom},
                            {tr("&Left"), isRightToLeft_ ? now.end : now.start},
                            {tr("&Right"), isRightToLeft_ ? now.start : now.end},
                            {tr("Between r&ows"), now.insideH, 0, hasRows},
                            {tr("Between col&umns"), now.insideV, 0, hasColumns}},
                           look_.cell.shading);
}

std::vector<Emu> TableDialog::widths() const {
    const std::optional<Emu> table = lengthOf(*width_), column = lengthOf(*columnWidth_);
    if (!table && !column)
        return {};
    std::vector<Emu> result = table && sumOf(columns_) > 0 ? scaledTo(columns_, *table) : columns_;
    for (std::size_t i = area_.firstColumn; column && i < area_.endColumn; ++i)
        result[i] = *column;
    for (Emu& width : result)
        width = std::max<Emu>(width, 1);
    return result;
}

// The lines of the borders page, in the order of makeBorders().
std::array<std::optional<Border> AreaBorders::*, 6> TableDialog::lines() const {
    const auto start = &AreaBorders::start, end = &AreaBorders::end;
    return {&AreaBorders::top,
            &AreaBorders::bottom,
            isRightToLeft_ ? end : start,
            isRightToLeft_ ? start : end,
            &AreaBorders::insideH,
            &AreaBorders::insideV};
}

Result<Transaction> TableDialog::change(const EditContext& context) const {
    TablePropsPatch table;
    if (const std::optional<int> side = alignment_->changed())
        table.set(&TableProps::alignment, *side == 1                       ? Alignment::Center
                                          : (*side == 2) != isRightToLeft_ ? Alignment::End
                                                                           : Alignment::Start);
    RowPropsPatch rows;
    if (const std::optional<HeightRule> rule = rule_->changedValue())
        rows.set(&RowProps::heightRule, *rule);
    if (const std::optional<Emu> height = height_->isEnabled() ? lengthOf(*height_) : std::nullopt)
        rows.set(&RowProps::height, *height);
    if (const std::optional<bool> splits = splits_->changed())
        rows.set(&RowProps::cantSplit, !*splits);
    if (const std::optional<bool> repeats = repeats_->changed())
        rows.set(&RowProps::repeatAsHeader, *repeats);
    CellPropsPatch cells;
    if (const std::optional<VerticalAlignment> vertical = vertical_->changedValue())
        cells.set(&CellProps::verticalAlignment, *vertical);
    if (const std::optional<Shading> shading = borders_->shading())
        cells.set(&CellProps::shading, *shading);
    AreaBorders borders;
    const auto sides = lines();
    for (std::size_t i = 0; i < sides.size(); ++i)
        borders.*sides.at(i) = borders_->changed(i);
    // Where a line differs along the way, each border of it keeps what the user has not touched.
    const auto changePart = [&](std::optional<Border> AreaBorders::* line, const Border& now) {
        return borders_->changedPart(static_cast<std::size_t>(std::ranges::find(sides, line) - sides.begin()),
                                     now);
    };
    std::vector<Command> commands{[&](const EditContext& now) { return applyTableProps(now, table); },
                                  [&](const EditContext& now) { return applyRowProps(now, rows); },
                                  [&](const EditContext& now) { return applyCellProps(now, cells); },
                                  [&](const EditContext& now) { return applyBorders(now, borders); }};
    if (borders_->hasChangedParts())
        commands.emplace_back([&](const EditContext& now) { return changeBorders(now, changePart); });
    const std::vector<Emu> columns = widths();
    if (!columns.empty())
        commands.emplace_back([&columns](const EditContext& now) { return setColumnWidths(now, columns); });
    return inOneStep(context, commands);
}

SplitCellDialog::SplitCellDialog(const EditContext& context, QWidget* parent)
    : FieldDialog(tr("Split Cell"), parent), context_(context) {
    auto* form = new QFormLayout;
    const auto add = [form](const QString& label, const QString& name, std::size_t most, int now) {
        auto* box = new QSpinBox;
        box->setAccessibleName(name);
        box->setRange(1, static_cast<int>(most));
        box->setValue(now);
        form->addRow(label, box);
        return box;
    };
    columns_ = add(tr("&Columns:"), tr("Columns"), DocumentLimits().tableColumns, 2);
    rows_ = add(tr("&Rows:"), tr("Rows"), maxNewTableCells, 1);
    column().addLayout(form);
    addButtons();
    watchFields(); // a refusal is gone once a number is changed
    columns_->setFocus();
    columns_->selectAll();
}

Result<Transaction> SplitCellDialog::change(const EditContext& context) const {
    return splitCell(context, static_cast<std::size_t>(rows_->value()),
                     static_cast<std::size_t>(columns_->value()));
}

void SplitCellDialog::accept() {
    if (const Result<Transaction> made = change(context_); !made.ok()) {
        QString why = QString::fromStdString(made.error().message);
        why.front() = why.front().toUpper();
        complain(why + QChar('.'), columns_);
        return;
    }
    FieldDialog::accept();
}

} // namespace de

#include "app/columns_dialog.h"

#include "app/number_text.h"
#include "layout/empty_page.h"

#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace de {

namespace {

constexpr Emu usualSpacing = fromPoints(36); // as layout takes it

double inUnits(Emu length) { return static_cast<double>(length) / usualUnit().emu; }
Emu fromUnits(double length) { return std::llround(length * usualUnit().emu); }

// The number of columns, if the field has a whole one.
std::optional<std::uint32_t> countIn(const NumberField& field) {
    const std::optional<double> number = field.number();
    if (!number || *number != std::floor(*number))
        return {};
    return static_cast<std::uint32_t>(*number);
}

} // namespace

ColumnsDialog::ColumnsDialog(const EditContext& context, std::optional<std::size_t> section, QWidget* parent)
    : FieldDialog(tr("Columns"), parent), context_(context), section_(section) {
    const std::vector<SectionEnd> sections = sectionsOf(context.document);
    const std::size_t index = section.value_or(sectionAt(context.document, context.selection.head));
    SectionProps look = *sections.at(std::min(index, sections.size() - 1)).props;
    now_.count = look.columnCount.value_or(1);
    now_.spacing = look.columnSpacing;
    now_.hasLine = look.columnSeparator.value_or(false);
    if (look.unequalColumns) {
        now_.unequal = *look.unequalColumns;
        now_.count = static_cast<std::uint32_t>(now_.unequal.size());
    }
    look.columnCount.reset();
    look.unequalColumns.reset();
    textWidth_ = emptyPage(look).body.rect.width;

    auto* form = new QFormLayout;
    count_ = new NumberField(tr("Number of columns"), 1, mostSectionColumns, 1, now_.count);
    form->addRow(tr("&Number of columns:"), count_);
    equal_ = new CheckField(tr("&Equal width"), now_.unequal.empty());
    form->addRow(equal_);
    spacing_ = new NumberField(tr("Space between columns"), 0, inUnits(maxLength), 0.25,
                               inUnits(now_.spacing.value_or(usualSpacing)));
    auto* spacingLabel = new QLabel(tr("&Space between (%1):").arg(usualUnit().name));
    spacingLabel->setBuddy(spacing_);
    form->addRow(spacingLabel, spacing_);
    widths_ = new QTableWidget(0, 2);
    widths_->setAccessibleName(tr("Widths of the columns"));
    widths_->setHorizontalHeaderLabels(
        {tr("Width (%1)").arg(usualUnit().name), tr("Space after (%1)").arg(usualUnit().name)});
    widths_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    widths_->setEditTriggers(QAbstractItemView::AllEditTriggers);
    widths_->setTabKeyNavigation(false); // Tab goes on to the next field
    widths_->setMinimumWidth(300);
    auto* widthsLabel = new QLabel(tr("&Widths:"));
    widthsLabel->setBuddy(widths_);
    form->addRow(widthsLabel, widths_);
    line_ = new CheckField(tr("&Line between"), now_.hasLine);
    form->addRow(line_);
    const Selection& selection = context.selection;
    const bool areMany = !section && sectionAt(context.document, selection.anchor) !=
                                         sectionAt(context.document, selection.head);
    scope_ = new ChoiceBox(tr("Apply to"),
                           {areMany ? tr("Selected sections") : tr("This section"), tr("Whole document")}, 0);
    form->addRow(tr("&Apply to:"), scope_);
    column().addLayout(form);
    addButtons();

    shown_ = now_.unequal.empty() ? equalWidths() : now_.unequal;
    showWidths();
    enable();
    watchFields();
    connect(widths_, &QTableWidget::itemChanged, this, &ColumnsDialog::clearProblem);
    const auto again = [this] { // equal ones, of which the user can make his own
        shown_ = equalWidths();
        showWidths();
        enable();
    };
    connect(count_, &QLineEdit::textChanged, this, [this, again] {
        if (const std::optional<std::uint32_t> count = countIn(*count_); count && *count != shown_.size())
            again();
    });
    connect(equal_, &QCheckBox::toggled, this, again);
    count_->setFocus();
    count_->selectAll();
}

std::vector<Column> ColumnsDialog::equalWidths() const {
    const std::uint32_t count = countIn(*count_).value_or(1);
    const std::optional<double> typed = spacing_->number();
    const Emu space = typed ? fromUnits(*typed) : usualSpacing;
    const Emu width = std::max<Emu>((textWidth_ - space * (count - 1)) / count, 1);
    std::vector<Column> result(count, Column{width, space});
    result.back().spaceAfter = 0;
    return result;
}

void ColumnsDialog::showWidths() {
    const QSignalBlocker quiet(widths_);
    widths_->setRowCount(static_cast<int>(shown_.size()));
    for (int row = 0; row < widths_->rowCount(); ++row) {
        const Column& each = shown_[static_cast<std::size_t>(row)];
        widths_->setItem(row, 0, new QTableWidgetItem(numberText(inUnits(each.width))));
        auto* after = new QTableWidgetItem(numberText(inUnits(each.spaceAfter)));
        if (row + 1 == widths_->rowCount())
            after->setFlags(Qt::NoItemFlags); // nothing comes after the last one
        widths_->setItem(row, 1, after);
    }
}

// Empty if one of them is no number. A cell that still shows what it was filled with keeps the exact length.
std::vector<Column> ColumnsDialog::ownWidths() const {
    std::vector<Column> result = shown_;
    for (int row = 0; row < widths_->rowCount(); ++row) {
        Column& each = result[static_cast<std::size_t>(row)];
        for (const auto& [column, length] : {std::pair{0, &each.width}, std::pair{1, &each.spaceAfter}}) {
            const QString text = widths_->item(row, column)->text();
            if (text == numberText(inUnits(*length)))
                continue;
            const std::optional<double> typed = numberFrom(text);
            if (!typed || *typed < 0 || *typed > inUnits(maxLength))
                return {};
            *length = fromUnits(*typed);
        }
    }
    return result;
}

void ColumnsDialog::enable() {
    const bool isMany = shown_.size() > 1;
    equal_->setEnabled(isMany);
    line_->setEnabled(isMany);
    spacing_->setEnabled(isMany && equal_->isChecked());
    widths_->setEnabled(isMany && !equal_->isChecked());
}

Result<Transaction> ColumnsDialog::change(const EditContext& context) const {
    SectionColumns made{.count = countIn(*count_).value_or(now_.count),
                        .spacing = now_.spacing,
                        .hasLine = line_->isChecked()};
    if (spacing_->isChanged() && spacing_->number())
        made.spacing = fromUnits(*spacing_->number());
    bool isTouched = count_->isChanged() || spacing_->isChanged() || equal_->changed() || line_->changed() ||
                     scope_->changed();
    if (!equal_->isChecked() && made.count > 1) {
        made.unequal = ownWidths();
        isTouched = isTouched || made.unequal != shown_;
    }
    if (!isTouched)
        return Transaction{};
    return setColumns(context, made, scope_->chosen() == 1 ? SectionScope::Document : SectionScope::Selected,
                      section_);
}

void ColumnsDialog::accept() {
    if (!countIn(*count_)) {
        complain(count_->rule(), count_);
        return;
    }
    if (spacing_->isEnabled() && !spacing_->number()) {
        complain(spacing_->rule(), spacing_);
        return;
    }
    if (widths_->isEnabled() && ownWidths().empty()) {
        complain(tr("Each width and space must be a number."), widths_);
        return;
    }
    if (const Result<Transaction> made = change(context_); !made.ok()) {
        QString why = QString::fromStdString(made.error().message);
        why.front() = why.front().toUpper();
        complain(why + QChar('.'), count_);
        return;
    }
    FieldDialog::accept();
}

} // namespace de

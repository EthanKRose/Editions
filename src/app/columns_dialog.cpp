#include "app/columns_dialog.h"

#include "app/number_text.h"
#include "app/one_step.h"
#include "layout/empty_page.h"

#include <QApplication>
#include <QFormLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <tuple>

namespace de {

namespace {

constexpr Emu usualSpacing = fromPoints(36); // as layout takes it

double inUnits(Emu length) { return static_cast<double>(length) / usualUnit().emu; }
Emu fromUnits(double length) { return std::llround(length * usualUnit().emu); }

// The columns that these properties make. No more than a section may have, however many a file gives it.
SectionColumns columnsOf(const SectionProps& section) {
    SectionColumns result{.count = std::min(section.columnCount.value_or(1), mostSectionColumns),
                          .spacing = section.columnSpacing,
                          .hasLine = section.columnSeparator.value_or(false)};
    if (const auto& own = section.unequalColumns) {
        result.count = static_cast<std::uint32_t>(std::min<std::size_t>(own->size(), mostSectionColumns));
        result.unequal.assign(own->begin(), own->begin() + result.count);
    }
    return result;
}

// Tab in the editor of a cell leaves the table, as it does where none is open; the view would go on to the
// next cell, and never let the focus out.
class LeavingDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate; // the parent is the view

    bool eventFilter(QObject* watched, QEvent* event) override {
        auto* editor = qobject_cast<QWidget*>(watched);
        const auto* key = event->type() == QEvent::KeyPress ? static_cast<QKeyEvent*>(event) : nullptr;
        if (!editor || !key || (key->key() != Qt::Key_Tab && key->key() != Qt::Key_Backtab))
            return QStyledItemDelegate::eventFilter(watched, event);
        Q_EMIT commitData(editor);
        Q_EMIT closeEditor(editor, NoHint);
        QKeyEvent again(QEvent::KeyPress, key->key(), key->modifiers());
        QCoreApplication::sendEvent(parent(), &again);
        return true;
    }
};

// Only the line between, which setColumns() would refuse where a column of a file is narrower than it makes
// one. Columns are not tracked (SPEC 6.4), so an older record takes the line along.
Transaction setLine(const EditContext& context, bool hasLine, std::size_t section) {
    EditContext untracked = context;
    untracked.tracking = false;
    Transaction result = applySectionProps(
        untracked,
        [hasLine](const SectionProps& old) {
            SectionProps now = old;
            now.columnSeparator = hasLine;
            if (old.propsChange) {
                PropsChange<SectionProps> record = *old.propsChange;
                SectionProps before = *record.old;
                before.columnSeparator = hasLine;
                record.old = std::make_shared<const SectionProps>(std::move(before));
                now.propsChange = std::make_shared<const PropsChange<SectionProps>>(std::move(record));
            }
            return now;
        },
        SectionScope::Selected, section);
    result.label = UndoLabel::Columns;
    return result;
}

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
    now_ = columnsOf(look);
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
    // Not on arriving at a cell, or Tab could not pass through.
    widths_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::SelectedClicked |
                             QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    widths_->setItemDelegate(new LeavingDelegate(widths_));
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
    // Not at each letter, which would throw own widths away on the way to the same number. The arrow keys
    // give whole numbers, and leave the field unmodified.
    connect(count_, &QLineEdit::textChanged, this, &ColumnsDialog::enable);
    connect(count_, &QLineEdit::editingFinished, this, &ColumnsDialog::takeCount);
    connect(count_, &QLineEdit::textEdited, this, [this] {
        if (!count_->isModified())
            takeCount();
    });
    connect(spacing_, &QLineEdit::textChanged, this, [this] {
        if (equal_->isChecked()) { // which the table of widths shows
            shown_ = equalWidths();
            showWidths();
        }
    });
    connect(equal_, &QCheckBox::toggled, this, again);
    count_->setFocus();
    count_->selectAll();
}

void ColumnsDialog::takeCount() {
    if (const std::optional<std::uint32_t> count = countIn(*count_); count && *count != shown_.size()) {
        shown_ = equalWidths();
        showWidths();
        enable();
    }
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
    const bool isMany = countIn(*count_).value_or(static_cast<std::uint32_t>(shown_.size())) > 1;
    equal_->setEnabled(isMany);
    line_->setEnabled(isMany);
    spacing_->setEnabled(isMany && equal_->isChecked());
    widths_->setEnabled(isMany && !equal_->isChecked());
}

// What the user has not touched stays as it is in each section, as in the page setup.
Result<Transaction> ColumnsDialog::change(const EditContext& context) const {
    const std::uint32_t count = countIn(*count_).value_or(now_.count);
    const bool isEqual = equal_->isChecked() || count == 1;
    const std::vector<Column> own = isEqual ? std::vector<Column>() : ownWidths();
    if (!isEqual && own.empty())
        return Error{ErrorCode::InvalidArgument, "each width and space must be a number", "set the columns"};
    const bool isNewShape = count_->isChanged() || equal_->changed() || (!isEqual && own != now_.unequal);
    const std::optional<double> spacing = spacing_->changed();
    const std::optional<bool> line = line_->changed();
    if (!isNewShape && !spacing && !line)
        return Transaction{};

    const std::vector<SectionEnd> sections = sectionsOf(context.document);
    std::size_t first = 0, last = sections.size() - 1;
    if (scope_->chosen() != 1) {
        const Selection& selection = context.selection;
        std::tie(first, last) = std::minmax(section_.value_or(sectionAt(context.document, selection.anchor)),
                                            section_.value_or(sectionAt(context.document, selection.head)));
    }
    std::vector<Command> commands;
    for (std::size_t i = first; i <= last && i < sections.size(); ++i) {
        SectionColumns made = columnsOf(*sections[i].props);
        if (isNewShape) {
            made.count = count;
            made.unequal = own;
        }
        if (spacing)
            made.spacing = fromUnits(*spacing);
        if (line)
            made.hasLine = *line;
        if (!isNewShape && !spacing) {
            if (made.count > 1) // one column has nothing between
                commands.emplace_back(
                    [hasLine = *line, i](const EditContext& now) { return setLine(now, hasLine, i); });
            continue;
        }
        commands.emplace_back(
            [made, i](const EditContext& now) { return setColumns(now, made, SectionScope::Selected, i); });
    }
    return inOneStep(context, commands);
}

void ColumnsDialog::accept() {
    // The editor of a cell can be open still, where a click on a button takes no focus.
    if (QWidget* open = QApplication::focusWidget(); open && open != widths_ && widths_->isAncestorOf(open))
        open->clearFocus();
    takeCount();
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
        complain(sentence(made.error().message),
                 widths_->isEnabled() ? static_cast<QWidget*>(widths_) : count_);
        return;
    }
    FieldDialog::accept();
}

} // namespace de

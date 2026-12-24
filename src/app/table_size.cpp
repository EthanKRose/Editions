#include "app/table_size.h"

#include "core/base/document_limits.h"
#include "core/commands/tables.h"

#include <QAccessible>
#include <QDialogButtonBox>
#include <QFontMetrics>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QSpinBox>

#include <algorithm>

namespace de {

namespace {

constexpr int step = 20, margin = 8; // of the squares, in logical pixels

} // namespace

TableSizeGrid::TableSizeGrid(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAccessibleName(tr("Table size"));
    reset();
}

void TableSizeGrid::reset() { choose(1, 1); }

QSize TableSizeGrid::sizeHint() const {
    return {2 * margin + mostColumns * step, 2 * margin + mostRows * step + fontMetrics().height()};
}

void TableSizeGrid::choose(int rows, int columns) {
    rows_ = std::clamp(rows, 1, mostRows);
    columns_ = std::clamp(columns, 1, mostColumns);
    setAccessibleDescription(tr("%1 columns, %2 rows").arg(columns_).arg(rows_));
    QAccessibleEvent changed(this, QAccessible::DescriptionChanged);
    QAccessible::updateAccessibility(&changed);
    update();
}

void TableSizeGrid::chooseAt(QPointF place) {
    choose(static_cast<int>(place.y() - margin) / step + 1, static_cast<int>(place.x() - margin) / step + 1);
}

void TableSizeGrid::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    for (int row = 0; row < mostRows; ++row)
        for (int column = 0; column < mostColumns; ++column) {
            const QRectF square(margin + column * step + 1.5, margin + row * step + 1.5, step - 4, step - 4);
            const bool isIn = row < rows_ && column < columns_;
            QColor line = palette().color(QPalette::WindowText); // shows on any background
            line.setAlphaF(0.4F);
            painter.setPen(isIn ? palette().color(QPalette::Highlight) : line);
            painter.setBrush(palette().color(isIn ? QPalette::Highlight : QPalette::Base));
            painter.drawRect(square);
        }
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawText(rect().adjusted(margin, 0, -margin, -margin / 2), Qt::AlignBottom | Qt::AlignHCenter,
                     tr("%1 columns, %2 rows").arg(columns_).arg(rows_));
}

void TableSizeGrid::mouseMoveEvent(QMouseEvent* event) { chooseAt(event->position()); }

void TableSizeGrid::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !rect().toRectF().contains(event->position()))
        return;
    chooseAt(event->position());
    Q_EMIT chosen(static_cast<std::size_t>(rows_), static_cast<std::size_t>(columns_));
}

void TableSizeGrid::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
    case Qt::Key_Left:
        choose(rows_, columns_ - 1);
        return;
    case Qt::Key_Right:
        choose(rows_, columns_ + 1);
        return;
    case Qt::Key_Up:
        choose(rows_ - 1, columns_);
        return;
    case Qt::Key_Down:
        if (rows_ < mostRows) {
            choose(rows_ + 1, columns_);
            return;
        }
        break; // on to what is below
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        Q_EMIT chosen(static_cast<std::size_t>(rows_), static_cast<std::size_t>(columns_));
        return;
    default:
        break;
    }
    QWidget::keyPressEvent(event); // leaves it to the menu around
}

InsertTableDialog::InsertTableDialog(QWidget* parent)
    : QDialog(parent), columns_(new QSpinBox), rows_(new QSpinBox) {
    setWindowTitle(tr("Insert Table"));
    constexpr auto mostColumns = static_cast<int>(DocumentLimits().tableColumns);
    constexpr auto mostCells = static_cast<int>(maxNewTableCells);
    columns_->setAccessibleName(tr("Columns"));
    columns_->setRange(1, mostColumns);
    columns_->setValue(3);
    rows_->setAccessibleName(tr("Rows"));
    const auto limitRows = [this] { rows_->setRange(1, mostCells / columns_->value()); };
    connect(columns_, &QSpinBox::valueChanged, this, limitRows);
    limitRows();
    rows_->setValue(3);
    auto* limits = new QLabel(tr("At most %1 columns, and %2 cells.")
                                  .arg(QLocale().toString(mostColumns), QLocale().toString(mostCells)));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* form = new QFormLayout(this);
    form->addRow(tr("&Columns:"), columns_);
    form->addRow(tr("&Rows:"), rows_);
    form->addRow(limits);
    form->addRow(buttons);
    columns_->selectAll();
}

std::size_t InsertTableDialog::rows() const { return static_cast<std::size_t>(rows_->value()); }
std::size_t InsertTableDialog::columns() const { return static_cast<std::size_t>(columns_->value()); }

} // namespace de

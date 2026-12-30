#include "app/dialog_fields.h"

#include "app/format_choices.h"
#include "app/number_text.h"

#include <QDialogButtonBox>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace de {

LengthUnit usualUnit() {
    if (QLocale::system().measurementSystem() == QLocale::ImperialUSSystem)
        return {914'400, NumberField::tr("in")};
    return {360'000, NumberField::tr("cm")};
}

// ---- Numbers ----

QString sentence(const std::string& message) {
    QString result = QString::fromStdString(message);
    if (!result.isEmpty())
        result.front() = result.front().toUpper();
    return result + QChar('.');
}

NumberField::NumberField(const QString& name, double least, double most, double step,
                         std::optional<double> now)
    : least_(least), most_(most), step_(step), first_(now ? numberText(*now) : QString()) {
    setText(first_);
    setAccessibleName(name);
    setMaxLength(40);
    setFixedWidth(90);
}

void NumberField::setRange(double least, double most) {
    least_ = least;
    most_ = most;
}

std::optional<double> NumberField::number() const {
    const std::optional<double> typed = numberFrom(text());
    return typed && *typed >= least_ && *typed <= most_ ? typed : std::nullopt;
}

QString NumberField::rule() const {
    return tr("%1 must be a number from %2 to %3.")
        .arg(accessibleName(), numberText(least_), numberText(most_));
}

void NumberField::keyPressEvent(QKeyEvent* event) {
    const int by = event->key() == Qt::Key_Up ? 1 : event->key() == Qt::Key_Down ? -1 : 0;
    if (by == 0) {
        QLineEdit::keyPressEvent(event);
        return;
    }
    const double next = numberFrom(text()).value_or(0) + by * step_;
    setText(numberText(std::clamp(next, least_, most_)));
    Q_EMIT textEdited(text()); // setText() does not, but the user did it
    selectAll();
}

// ---- Choices ----

ChoiceBox::ChoiceBox(const QString& name, const QStringList& choices, std::optional<int> now)
    : first_(now.value_or(-1)) {
    addItems(choices);
    setCurrentIndex(first_);
    setAccessibleName(name);
}

std::optional<int> ChoiceBox::chosen() const {
    return currentIndex() < 0 ? std::nullopt : std::optional(currentIndex());
}

ColorBox::ColorBox(const QString& name, const QString& automatic, std::optional<Color> now)
    : first_(now), color_(now) {
    setAccessibleName(name);
    for (const auto& [text, color] : namedColors()) {
        addItem(swatch(toQColor(color)), color.automatic ? automatic : text);
        colors_.push_back(color);
    }
    addItem(tr("More Colors…"));
    if (now)
        show(*now);
    else
        setCurrentIndex(-1);
    connect(this, &QComboBox::activated, this, &ColorBox::choose);
}

void ColorBox::show(const Color& color) {
    auto found = std::ranges::find(colors_, color);
    if (found == colors_.end()) {
        insertItem(static_cast<int>(colors_.size()), swatch(toQColor(color)),
                   toQColor(color).name().toUpper());
        colors_.push_back(color);
        found = std::prev(colors_.end());
    }
    setCurrentIndex(static_cast<int>(found - colors_.begin()));
}

void ColorBox::choose(int index) {
    if (index < static_cast<int>(colors_.size()))
        color_ = colors_[static_cast<std::size_t>(index)];
    else if (const std::optional<Color> picked = pickColor(color_.value_or(Color{}), this))
        color_ = picked;
    if (color_)
        show(*color_);
    else
        setCurrentIndex(-1);
}

CheckField::CheckField(const QString& text, std::optional<bool> now)
    : QCheckBox(text), first_(!now   ? Qt::PartiallyChecked
                              : *now ? Qt::Checked
                                     : Qt::Unchecked) {
    setTristate(!now);
    setCheckState(first_);
    QString name = text;
    setAccessibleName(name.remove(QChar('&')));
}

std::optional<bool> CheckField::changed() const {
    if (checkState() == first_ || checkState() == Qt::PartiallyChecked)
        return {};
    return isChecked();
}

// ---- The dialog ----

FieldDialog::FieldDialog(const QString& title, QWidget* parent)
    : QDialog(parent), column_(new QVBoxLayout(this)), problem_(new QLabel) {
    setWindowTitle(title);
    problem_->setAccessibleName(tr("Problem"));
    problem_->setWordWrap(true);
}

void FieldDialog::addButtons() {
    column_->addWidget(problem_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &FieldDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    column_->addWidget(buttons);
}

void FieldDialog::watchFields() {
    const auto tell = [this] {
        clearProblem();
        Q_EMIT changed();
    };
    for (const QLineEdit* each : findChildren<QLineEdit*>())
        connect(each, &QLineEdit::textChanged, this, tell);
    for (const QComboBox* each : findChildren<QComboBox*>()) {
        connect(each, &QComboBox::currentIndexChanged, this, tell);
        connect(each, &QComboBox::activated, this, tell); // after a color was picked
    }
    for (const CheckField* each : findChildren<CheckField*>())
        connect(each, &QCheckBox::clicked, this, tell);
}

void FieldDialog::clearProblem() { problem_->clear(); }

void FieldDialog::complain(const QString& text, QWidget* field) {
    for (QWidget* page = field; page; page = page->parentWidget())
        for (QTabWidget* parts : findChildren<QTabWidget*>())
            if (parts->indexOf(page) >= 0)
                parts->setCurrentWidget(page);
    problem_->setText(text);
    field->setFocus();
    if (auto* line = qobject_cast<QLineEdit*>(field))
        line->selectAll();
}

void FieldDialog::accept() {
    for (NumberField* each : findChildren<NumberField*>())
        if (!each->isRight()) {
            complain(each->rule(), each);
            return;
        }
    QDialog::accept();
}

} // namespace de

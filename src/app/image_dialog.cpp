#include "app/image_dialog.h"

#include "app/number_text.h"
#include "layout/region.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <optional>

namespace de {

namespace {

// Reads and writes numbers as the other dialogs do. Where the comma separates thousands, the one of Qt makes
// 105 of "10,5", or 10 if 105 is too much, and the same of "10.5" where the point does.
class LengthBox : public QDoubleSpinBox {
public:
    QValidator::State validate(QString& text, int& /*place*/) const override {
        static const QRegularExpression begun(QStringLiteral("^[0-9]*([.,][0-9]{0,2})?$"));
        const QString plain = withoutSuffix(text);
        const std::optional<double> number = numberFrom(plain, locale());
        if (!begun.match(QString(plain).replace(locale().decimalPoint(), QLatin1String("."))).hasMatch() ||
            number > maximum())
            return QValidator::Invalid;
        return number >= minimum() ? QValidator::Acceptable : QValidator::Intermediate;
    }
    double valueFromText(const QString& text) const override {
        return numberFrom(withoutSuffix(text), locale()).value_or(value());
    }
    QString textFromValue(double value) const override { return numberText(value, locale()); }

private:
    QString withoutSuffix(QString text) const {
        if (text.endsWith(suffix()))
            text.chop(suffix().size());
        return text.trimmed();
    }
};

} // namespace

ImageDialog::ImageDialog(Emu width, Emu height, const QString& text, const QLocale& locale, QWidget* parent)
    : QDialog(parent), width_(width), height_(height) {
    const bool isMetric = locale.measurementSystem() != QLocale::ImperialUSSystem;
    unit_ = isMetric ? 360'000 : 914'400;
    setLocale(locale);
    setWindowTitle(tr("Image"));
    auto* form = new QFormLayout(this);
    const auto addLength = [&](const QString& label, const QString& name, Emu length, bool isWidth) {
        auto* field = new LengthBox;
        field->setDecimals(2);
        field->setSingleStep(0.1);
        field->setSuffix(isMetric ? tr(" cm") : tr(" in"));
        field->setRange(0.01, static_cast<double>(maxLength) / unit_);
        field->setValue(static_cast<double>(length) / unit_);
        field->setAccessibleName(name);
        connect(field, &QDoubleSpinBox::valueChanged, this,
                [this, isWidth](double value) { resizeTo(isWidth, value); });
        form->addRow(label, field);
        return field;
    };
    across_ = addLength(tr("&Width:"), tr("Width"), width, true);
    down_ = addLength(tr("&Height:"), tr("Height"), height, false);
    lock_ = new QCheckBox(tr("&Keep proportions"));
    lock_->setAccessibleName(tr("Keep proportions"));
    lock_->setChecked(true);
    connect(lock_, &QCheckBox::toggled, this, &ImageDialog::lock);
    form->addRow(lock_);
    text_ = new QPlainTextEdit(text);
    text_->setAccessibleName(tr("Alternative text"));
    text_->setTabChangesFocus(true);
    text_->setPlaceholderText(tr("What the picture shows, for people who cannot see it"));
    form->addRow(tr("&Alternative text:"), text_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    form->addRow(buttons);
    lock();
    across_->selectAll();
}

QString ImageDialog::text() const { return text_->toPlainText(); }

void ImageDialog::lock() {
    ratio_ = lock_->isChecked() ? static_cast<double>(height_) / static_cast<double>(width_) : 0;
    const QSignalBlocker noWidth(across_), noHeight(down_);
    // So that neither can push the other over the limit.
    const double most = static_cast<double>(maxLength) / unit_;
    across_->setMaximum(ratio_ > 1 ? most / ratio_ : most);
    down_->setMaximum(ratio_ > 0 && ratio_ < 1 ? most * ratio_ : most);
}

void ImageDialog::resizeTo(bool isWidth, double value) {
    const auto toEmu = [](double length) { return std::max<Emu>(std::llround(length), 1); };
    (isWidth ? width_ : height_) = toEmu(value * unit_);
    if (ratio_ <= 0)
        return;
    const double other = isWidth ? value * ratio_ : value / ratio_;
    (isWidth ? height_ : width_) = toEmu(other * unit_);
    QDoubleSpinBox* field = isWidth ? down_ : across_;
    const QSignalBlocker noSignal(field);
    field->setValue(other);
}

} // namespace de

#include "app/image_dialog.h"

#include "app/number_text.h"
#include "app/one_step.h"
#include "core/commands/images.h"
#include "layout/region.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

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

ImageDialog::ImageDialog(Emu width, Emu height, const QString& text, const QLocale& locale, QWidget* parent,
                         const ImageLayout& layout)
    : FieldDialog(tr("Image"), parent), width_(width), height_(height) {
    const bool isMetric = locale.measurementSystem() != QLocale::ImperialUSSystem;
    unit_ = isMetric ? 360'000 : 914'400;
    setLocale(locale);
    auto* form = new QFormLayout;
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
    // In the order of WrapMode, behind "in the line". Tight and through only for a picture that has one.
    const QStringList names{tr("In line with text"), tr("Square"),           tr("Tight"),      tr("Through"),
                            tr("Top and bottom"),    tr("In front of text"), tr("Behind text")};
    QStringList offered;
    std::vector<int> modes; // of what is offered, -1 for "in the line"
    int current = 0;
    for (int mode = -1; mode < names.size() - 1; ++mode) {
        const bool isCurrent = layout ? mode == static_cast<int>(layout->wrap) : mode == -1;
        const bool isContour =
            mode == static_cast<int>(WrapMode::Tight) || mode == static_cast<int>(WrapMode::Through);
        if (isContour && !isCurrent)
            continue;
        if (isCurrent)
            current = static_cast<int>(modes.size());
        modes.push_back(mode);
        offered += names[mode + 1];
    }
    wrap_ = new ChoiceBox(tr("Wrap text"), offered, current);
    for (int i = 0; i < wrap_->count(); ++i)
        wrap_->setItemData(i, modes[static_cast<std::size_t>(i)]);
    form->addRow(tr("Wrap te&xt:"), wrap_);
    // A position by the page, the margin or an alignment shows as empty, and stays unless one is typed.
    const auto offset = [this, &layout](FloatPosition FloatLayout::* which, FloatOrigin from) {
        const bool isKnown = layout && ((*layout).*which).origin == from && !((*layout).*which).alignment;
        return isKnown ? std::optional(static_cast<double>(((*layout).*which).offset) / unit_) : std::nullopt;
    };
    const double most = static_cast<double>(maxLength) / unit_;
    const auto addOffset = [&](const QString& label, const QString& name, std::optional<double> now) {
        auto* field = new NumberField(name, -most, most, 0.25, now);
        auto* line = new QHBoxLayout;
        line->addWidget(field);
        line->addWidget(new QLabel(isMetric ? tr("cm") : tr("in")));
        line->addStretch(1);
        auto* heading = new QLabel(label);
        heading->setBuddy(field);
        form->addRow(heading, line);
        return field;
    };
    fromLeft_ = addOffset(tr("From the &left of the column:"), tr("From the left of the column"),
                          offset(&FloatLayout::horizontal, FloatOrigin::Column));
    fromTop_ = addOffset(tr("From the &top of the paragraph:"), tr("From the top of the paragraph"),
                         offset(&FloatLayout::vertical, FloatOrigin::Paragraph));
    const auto enable = [this] {
        const bool isOnPage = wrap_->currentData().toInt() >= 0;
        fromLeft_->setEnabled(isOnPage);
        fromTop_->setEnabled(isOnPage);
    };
    connect(wrap_, &QComboBox::currentIndexChanged, this, enable);
    enable();
    column().addLayout(form);
    addButtons();
    watchFields();
    lock();
    across_->selectAll();
}

QString ImageDialog::text() const { return text_->toPlainText(); }

Result<Transaction> ImageDialog::change(const EditContext& context,
                                        const std::optional<ImagePlace>& place) const {
    const auto size = [this](const EditContext& now) { return resizeImage(now, width_, height_); };
    const auto alternative = [this](const EditContext& now) -> Result<Transaction> {
        return setImageText(now, text().toStdU16String());
    };
    const auto wrapping = [this, &place](const EditContext& now) -> Result<Transaction> {
        if (!wrap_->changed())
            return Transaction{};
        const int mode = wrap_->currentData().toInt();
        return mode < 0 ? setImageLayout(now, {}) : wrapImage(now, static_cast<WrapMode>(mode), place);
    };
    const auto position = [this](const EditContext& now) -> Result<Transaction> {
        const std::optional<SelectedImage> picture = selectedImage(now.document, now.selection);
        if (!picture || !picture->image->layout)
            return Transaction{};
        FloatLayout layout = *picture->image->layout;
        const auto put = [this](FloatPosition& to, FloatOrigin from, const NumberField& field) {
            if (const std::optional<double> typed = field.changed())
                to = {from, std::llround(*typed * unit_), {}};
        };
        put(layout.horizontal, FloatOrigin::Column, *fromLeft_);
        put(layout.vertical, FloatOrigin::Paragraph, *fromTop_);
        // Not the same layout again: where only "in the line" is allowed, that would be refused.
        if (layout == *picture->image->layout)
            return Transaction{};
        return setImageLayout(now, layout);
    };
    return inOneStep(context, {size, alternative, wrapping, position});
}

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

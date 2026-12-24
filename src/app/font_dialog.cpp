#include "app/font_dialog.h"

#include "app/font_box.h"
#include "app/format_choices.h"
#include "app/look_preview.h"
#include "core/text/legal_text.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>

#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace de {

FontDialog::FontDialog(const Document& document, const TextLook& look, QWidget* parent)
    : FieldDialog(tr("Font"), parent), look_(look), preview_(new LookPreview(document, 300)) {
    const RunProps& text = look.text;
    font_ = new FontBox;
    font_->setEditText(QString::fromStdU16String(text.fontAscii.value_or(std::u16string())));
    size_ = new NumberField(tr("Size"), leastFontSize, mostFontSize, 1,
                            text.size ? std::optional(toPoints(*text.size)) : std::nullopt);
    bold_ = new CheckField(tr("&Bold"), text.bold);
    italic_ = new CheckField(tr("&Italic"), text.italic);
    strike_ = new CheckField(tr("Stri&kethrough"), text.strike);
    caps_ = new CheckField(tr("&All capitals"), text.caps);
    smallCaps_ = new CheckField(tr("S&mall capitals"), text.smallCaps);
    underline_ =
        new ValueBox<UnderlineStyle>(tr("Underline"),
                                     {{tr("None"), UnderlineStyle::None},
                                      {tr("Single"), UnderlineStyle::Single},
                                      {tr("Words only"), UnderlineStyle::Words},
                                      {tr("Double"), UnderlineStyle::Double},
                                      {tr("Thick"), UnderlineStyle::Thick},
                                      {tr("Dotted"), UnderlineStyle::Dotted},
                                      {tr("Dashed"), UnderlineStyle::Dashed},
                                      {tr("Dots and dashes"), UnderlineStyle::DotDash},
                                      {tr("Wave"), UnderlineStyle::Wave}},
                                     text.underline ? std::optional(text.underline->style) : std::nullopt);
    position_ = new ValueBox<VerticalPosition>(tr("Position"),
                                               {{tr("Normal"), VerticalPosition::Baseline},
                                                {tr("Superscript"), VerticalPosition::Superscript},
                                                {tr("Subscript"), VerticalPosition::Subscript}},
                                               text.verticalPosition);
    color_ = new ColorBox(tr("Text color"), tr("Automatic"), text.color);
    highlight_ = new ValueBox<Highlight>(tr("Highlight"), namedHighlights(), text.highlight);
    for (int i = 0; const auto& each : namedHighlights())
        highlight_->setItemIcon(i++, swatch(highlightColor(each.second)));

    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("&Font:"), font_);
    form->addRow(tr("&Size (pt):"), size_);
    form->addRow(tr("&Underline:"), underline_);
    form->addRow(tr("&Position:"), position_);
    form->addRow(tr("Text &color:"), color_);
    form->addRow(tr("&Highlight:"), highlight_);
    auto* checks = new QVBoxLayout;
    for (CheckField* each : {bold_, italic_, strike_, smallCaps_, caps_})
        checks->addWidget(each);
    checks->addStretch();
    auto* fields = new QHBoxLayout;
    fields->addLayout(form, 1);
    fields->addSpacing(16);
    fields->addLayout(checks);
    column().addLayout(fields);
    column().addWidget(preview_);
    addButtons();

    const auto exclude = [](CheckField* one, CheckField* other) {
        connect(one, &QCheckBox::clicked, other, [one, other] {
            if (one->checkState() == Qt::Checked)
                other->setCheckState(Qt::Unchecked);
        });
    };
    exclude(caps_, smallCaps_);
    exclude(smallCaps_, caps_);
    watchFields();
    connect(this, &FontDialog::changed, this, &FontDialog::showSample);
    showSample();
    size_->setFocus();
    size_->selectAll();
}

RunPropsPatch FontDialog::patch() const {
    RunPropsPatch result;
    if (const std::u16string font = legalText(font_->currentText().trimmed().toStdU16String());
        !font.empty() && font != look_.text.fontAscii)
        result = fontPatch(font);
    const auto set = [&result]<class Value>(std::optional<Value> RunProps::* field,
                                            const std::optional<Value>& value) {
        if (value)
            result.set(field, *value);
    };
    if (const std::optional<double> size = size_->changed()) {
        set(&RunProps::size, std::optional(fontSize(*size)));
        set(&RunProps::sizeComplex, std::optional(fontSize(*size)));
    }
    set(&RunProps::bold, bold_->changed());
    set(&RunProps::boldComplex, bold_->changed());
    set(&RunProps::italic, italic_->changed());
    set(&RunProps::italicComplex, italic_->changed());
    set(&RunProps::strike, strike_->changed());
    set(&RunProps::caps, caps_->changed());
    set(&RunProps::smallCaps, smallCaps_->changed());
    if (const std::optional<UnderlineStyle> style = underline_->changedValue())
        result.set(&RunProps::underline, Underline{*style, look_.text.underline.value_or(Underline{}).color});
    set(&RunProps::verticalPosition, position_->changedValue());
    set(&RunProps::color, color_->changed());
    set(&RunProps::highlight, highlight_->changedValue());
    return result;
}

void FontDialog::showSample() {
    LookPreview::Sample sample{
        tr("The quick brown fox jumps over the lazy dog."), {}, patch().applied(look_.text)};
    preview_->show({sample});
}

} // namespace de

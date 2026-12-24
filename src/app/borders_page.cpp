#include "app/borders_page.h"

#include "app/number_text.h"

#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdint>
#include <utility>

namespace de {

BordersPage::BordersPage(const std::vector<Line>& lines, const std::optional<Shading>& shading) {
    auto* checks = new QVBoxLayout;
    std::optional<Border> first; // of those that are there
    bool hasOneStyle = true, hasOneWidth = true, hasOneColor = true;
    for (const Line& line : lines) {
        const std::optional<Border>& border = line.now;
        auto* check = new CheckField(line.name, border ? std::optional(border->style != BorderStyle::None)
                                                       : std::nullopt);
        if (!line.isThere) {
            check->setCheckState(Qt::Unchecked);
            check->setEnabled(false);
        }
        checks->addWidget(check);
        lines_.push_back({line, check});
        if (border && border->style != BorderStyle::None) {
            const Border& other = first ? *first : *border;
            hasOneStyle = hasOneStyle && other.style == border->style;
            hasOneWidth = hasOneWidth && other.eighthPoints == border->eighthPoints;
            hasOneColor = hasOneColor && other.color == border->color;
            first = other;
        } else if (!border && line.isThere) {
            hasOneStyle = hasOneWidth = hasOneColor = false;
        }
        connect(check, &QCheckBox::clicked, this, &BordersPage::enableLines);
    }
    checks->addStretch();

    const Border shown = first.value_or(newBorder);
    style_ = new ValueBox<BorderStyle>(tr("Border style"),
                                       {{tr("Single"), BorderStyle::Single},
                                        {tr("Thick"), BorderStyle::Thick},
                                        {tr("Double"), BorderStyle::Double},
                                        {tr("Triple"), BorderStyle::Triple},
                                        {tr("Dotted"), BorderStyle::Dotted},
                                        {tr("Dashed"), BorderStyle::Dashed},
                                        {tr("Dots and dashes"), BorderStyle::DotDash},
                                        {tr("Two dots and dashes"), BorderStyle::DotDotDash},
                                        {tr("Wave"), BorderStyle::Wave}},
                                       hasOneStyle ? std::optional(shown.style) : std::nullopt);
    std::vector<std::uint32_t> widths{2, 4, 6, 8, 12, 18, 24, 36, 48};
    if (std::ranges::find(widths, shown.eighthPoints) == widths.end())
        widths.push_back(shown.eighthPoints);
    ValueBox<std::uint32_t>::Named named;
    for (const std::uint32_t each : widths)
        named.emplace_back(tr("%1 pt").arg(numberText(each / 8.0)), each);
    width_ = new ValueBox<std::uint32_t>(tr("Border width"), named,
                                         hasOneWidth ? std::optional(shown.eighthPoints) : std::nullopt);
    color_ = new ColorBox(tr("Border color"), tr("Automatic"),
                          hasOneColor ? std::optional(shown.color) : std::nullopt);
    const bool isPlain = shading && shading->pattern == ShadingPattern::Clear;
    shading_ = new ColorBox(tr("Shading"), tr("None"), isPlain ? std::optional(shading->fill) : std::nullopt);

    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("&Style:"), style_);
    form->addRow(tr("&Width:"), width_);
    form->addRow(tr("&Color:"), color_);
    auto* borders = new QGroupBox(tr("Borders"));
    auto* row = new QHBoxLayout(borders);
    row->addLayout(checks, 1);
    row->addLayout(form, 1);
    auto* below = new QFormLayout;
    below->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    below->addRow(tr("Sha&ding:"), shading_);
    auto* all = new QVBoxLayout(this);
    all->addWidget(borders);
    all->addLayout(below);
    all->addStretch();
    enableLines();
}

void BordersPage::enableLines() {
    const bool isAny = std::ranges::any_of(lines_, [](const Shown& each) { return each.check->isChecked(); });
    for (QWidget* each :
         {static_cast<QWidget*>(style_), static_cast<QWidget*>(width_), static_cast<QWidget*>(color_)})
        each->setEnabled(isAny);
}

Border BordersPage::withChanges(Border border) const {
    border.style = style_->changedValue().value_or(border.style);
    border.eighthPoints = width_->changedValue().value_or(border.eighthPoints);
    border.color = color_->changed().value_or(border.color);
    return border;
}

bool BordersPage::hasChangedParts() const {
    return (style_->changedValue() || width_->changedValue() || color_->changed()) &&
           std::ranges::any_of(lines_, [](const Shown& each) {
               return each.line.isThere && each.check->checkState() == Qt::PartiallyChecked;
           });
}

std::optional<Border> BordersPage::changedPart(std::size_t index, const Border& now) const {
    const auto& [line, check] = lines_.at(index);
    if (!line.isThere || check->checkState() != Qt::PartiallyChecked || now.style == BorderStyle::None)
        return {};
    const Border border = withChanges(now);
    return border == now ? std::nullopt : std::optional(border);
}

std::optional<Border> BordersPage::changed(std::size_t index) const {
    const auto& [line, check] = lines_.at(index);
    if (!line.isThere)
        return {};
    if (check->checkState() == Qt::Unchecked)
        return check->changed() ? std::optional(Border()) : std::nullopt;
    if (check->checkState() != Qt::Checked)
        return {};
    Border border;
    if (line.now && line.now->style != BorderStyle::None) {
        border = withChanges(*line.now);
    } else {
        border.style = style_->value().value_or(newBorder.style);
        border.eighthPoints = width_->value().value_or(newBorder.eighthPoints);
        border.color = color_->color().value_or(newBorder.color);
        border.space = line.space;
    }
    return line.now == border ? std::nullopt : std::optional(border);
}

std::optional<Shading> BordersPage::shading() const {
    const std::optional<Color> fill = shading_->changed();
    return fill ? std::optional(Shading{ShadingPattern::Clear, 0, {}, *fill}) : std::nullopt;
}

} // namespace de

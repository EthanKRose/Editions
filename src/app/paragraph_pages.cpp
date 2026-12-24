#include "app/paragraph_pages.h"

#include "app/number_text.h"
#include "layout/region.h"

#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <utility>

namespace de {

// ---- Tab stops ----

TabStopsPage::TabStopsPage(const std::optional<std::vector<TabStop>>& now, bool isRightToLeft)
    : unit_(usualUnit()) {
    for (const TabStop& stop : now.value_or(std::vector<TabStop>{}))
        first_[stop.position] = stop;
    now_ = first_;

    position_ = new NumberField(tr("Position"), 0, toUnits(maxLength), 1, {});
    kind_ = new ValueBox<TabKind>(tr("Tab alignment"),
                                  {{isRightToLeft ? tr("Right") : tr("Left"), TabKind::Start},
                                   {tr("Center"), TabKind::Center},
                                   {isRightToLeft ? tr("Left") : tr("Right"), TabKind::End},
                                   {tr("Decimal sign"), TabKind::Decimal},
                                   {tr("Vertical line"), TabKind::Bar}},
                                  TabKind::Start);
    leader_ = new ValueBox<TabLeader>(tr("Leader"),
                                      {{tr("None"), TabLeader::None},
                                       {tr("Dots"), TabLeader::Dot},
                                       {tr("Hyphens"), TabLeader::Hyphen},
                                       {tr("Underscores"), TabLeader::Underscore},
                                       {tr("Middle dots"), TabLeader::MiddleDot},
                                       {tr("Thick line"), TabLeader::Heavy}},
                                      TabLeader::None);
    list_ = new QListWidget;
    list_->setAccessibleName(tr("Tab stops"));
    auto* setButton = new QPushButton(tr("&Set"));
    remove_ = new QPushButton(tr("&Remove"));
    removeAll_ = new QPushButton(tr("Remove A&ll"));
    for (QPushButton* each : {setButton, remove_, removeAll_})
        each->setAutoDefault(false); // Enter is OK

    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("&Position (%1):").arg(unit_.name), position_);
    form->addRow(tr("&Alignment:"), kind_);
    form->addRow(tr("L&eader:"), leader_);
    auto* buttons = new QHBoxLayout;
    for (QPushButton* each : {setButton, remove_, removeAll_})
        buttons->addWidget(each);
    buttons->addStretch();
    auto* fields = new QVBoxLayout;
    fields->addLayout(form);
    fields->addLayout(buttons);
    if (!now) {
        auto* hint = new QLabel(
            tr("The paragraphs have different tab stops. What you set here is added to each of them."));
        hint->setWordWrap(true);
        fields->addWidget(hint);
    }
    fields->addStretch();
    auto* row = new QHBoxLayout(this);
    row->addWidget(list_, 1);
    row->addLayout(fields, 1);

    connect(setButton, &QPushButton::clicked, this, &TabStopsPage::set);
    connect(remove_, &QPushButton::clicked, this, &TabStopsPage::remove);
    connect(removeAll_, &QPushButton::clicked, this, [this] {
        now_.clear();
        position_->clear(); // or OK would set the one that is in it
        show();
        Q_EMIT changed();
    });
    connect(list_, &QListWidget::currentRowChanged, this, &TabStopsPage::showChosen);
    show();
}

double TabStopsPage::toUnits(Emu length) const { return static_cast<double>(length) / unit_.emu; }

void TabStopsPage::show(std::optional<Emu> chosen) {
    const QSignalBlocker noSignals(list_);
    list_->clear();
    for (const auto& [position, stop] : now_) {
        QStringList parts{numberText(toUnits(position)) + QChar(' ') + unit_.name, kind_->nameOf(stop.kind)};
        if (stop.leader != TabLeader::None)
            parts += leader_->nameOf(stop.leader);
        list_->addItem(parts.join(QStringLiteral(", ")));
        if (position == chosen)
            list_->setCurrentRow(list_->count() - 1);
    }
    remove_->setEnabled(list_->currentRow() >= 0);
    removeAll_->setEnabled(!now_.empty());
}

void TabStopsPage::showChosen() {
    remove_->setEnabled(list_->currentRow() >= 0);
    if (list_->currentRow() < 0)
        return;
    const TabStop& stop = std::next(now_.begin(), list_->currentRow())->second;
    position_->setText(numberText(toUnits(stop.position)));
    kind_->setCurrentText(kind_->nameOf(stop.kind));
    leader_->setCurrentText(leader_->nameOf(stop.leader));
}

// A position that shows one of the list means exactly that one, also if it has more places.
void TabStopsPage::set() {
    const std::optional<double> typed = position_->number();
    if (!typed) {
        Q_EMIT refused();
        return;
    }
    Emu position = std::llround(*typed * unit_.emu);
    for (const auto& [known, stop] : now_)
        if (numberText(toUnits(known)) == numberText(*typed))
            position = known;
    now_[position] = {position, kind_->value().value_or(TabKind::Start),
                      leader_->value().value_or(TabLeader::None)};
    show(position);
    position_->clear();
    position_->setFocus();
    Q_EMIT changed();
}

void TabStopsPage::remove() {
    if (list_->currentRow() < 0)
        return;
    now_.erase(std::next(now_.begin(), list_->currentRow()));
    position_->clear();
    show();
    Q_EMIT changed();
}

bool TabStopsPage::finish() {
    if (position_->isChanged()) // which is blank at first
        set();
    return !position_->isChanged();
}

std::vector<TabStop> TabStopsPage::changes() const {
    std::vector<TabStop> result;
    for (const auto& [position, stop] : first_)
        if (!now_.contains(position))
            result.push_back({position, TabKind::Clear, TabLeader::None});
    for (const auto& [position, stop] : now_)
        if (const auto before = first_.find(position); before == first_.end() || before->second != stop)
            result.push_back(stop);
    return result;
}

// ---- Borders and shading ----

BordersPage::BordersPage(const ParagraphProps& now) {
    const std::pair<Side, QString> sides[] = {{&ParagraphProps::borderTop, tr("&Above")},
                                              {&ParagraphProps::borderBottom, tr("&Below")},
                                              {&ParagraphProps::borderStart, tr("Be&fore the text")},
                                              {&ParagraphProps::borderEnd, tr("Af&ter the text")},
                                              {&ParagraphProps::borderBetween, tr("Bet&ween paragraphs")}};
    auto* checks = new QVBoxLayout;
    std::optional<Border> first; // of those that are there
    bool hasOneStyle = true, hasOneWidth = true, hasOneColor = true;
    for (const auto& [side, name] : sides) {
        const std::optional<Border>& border = now.*side;
        auto* check =
            new CheckField(name, border ? std::optional(border->style != BorderStyle::None) : std::nullopt);
        checks->addWidget(check);
        lines_.push_back({side, border, check});
        if (border && border->style != BorderStyle::None) {
            const Border& other = first ? *first : *border;
            hasOneStyle = hasOneStyle && other.style == border->style;
            hasOneWidth = hasOneWidth && other.eighthPoints == border->eighthPoints;
            hasOneColor = hasOneColor && other.color == border->color;
            first = other;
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
    const bool isPlain = now.shading && now.shading->pattern == ShadingPattern::Clear;
    shading_ =
        new ColorBox(tr("Shading"), tr("None"), isPlain ? std::optional(now.shading->fill) : std::nullopt);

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
    const bool isAny = std::ranges::any_of(lines_, [](const Line& line) { return line.check->isChecked(); });
    for (QWidget* each :
         {static_cast<QWidget*>(style_), static_cast<QWidget*>(width_), static_cast<QWidget*>(color_)})
        each->setEnabled(isAny);
}

void BordersPage::addTo(ParagraphPropsPatch& patch) const {
    for (const auto& [side, now, check] : lines_) {
        if (check->checkState() == Qt::Unchecked && check->changed())
            patch.set(side, Border{});
        if (check->checkState() != Qt::Checked)
            continue;
        Border border;
        if (now && now->style != BorderStyle::None) {
            border = *now;
            border.style = style_->changedValue().value_or(border.style);
            border.eighthPoints = width_->changedValue().value_or(border.eighthPoints);
            border.color = color_->changed().value_or(border.color);
        } else {
            border.style = style_->value().value_or(newBorder.style);
            border.eighthPoints = width_->value().value_or(newBorder.eighthPoints);
            border.color = color_->color().value_or(newBorder.color);
            const bool isBeside = side == &ParagraphProps::borderStart || side == &ParagraphProps::borderEnd;
            border.space = fromPoints(isBeside ? 4 : 1); // as Word does it
        }
        if (now != border)
            patch.set(side, border);
    }
    if (const std::optional<Color> fill = shading_->changed())
        patch.set(&ParagraphProps::shading, Shading{ShadingPattern::Clear, 0, {}, *fill});
}

} // namespace de

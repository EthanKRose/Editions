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

} // namespace de

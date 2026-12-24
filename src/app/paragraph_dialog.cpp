#include "app/paragraph_dialog.h"

#include "app/borders_page.h"
#include "app/look_preview.h"
#include "app/one_step.h"
#include "app/paragraph_pages.h"
#include "core/commands/draft.h"
#include "core/style/overlay.h"
#include "core/style/resolver.h"
#include "layout/region.h"

#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QTabWidget>
#include <QVBoxLayout>

#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace de {

namespace {

constexpr auto point = static_cast<double>(emuPerPoint);

enum Side : std::uint8_t { Left, Center, Right, Justified, Distributed }; // as the box shows them

std::optional<int> sideOf(const ParagraphProps& look) {
    if (look.alignment == Alignment::Center)
        return Center;
    if (look.alignment == Alignment::Justify)
        return Justified;
    if (look.alignment == Alignment::Distribute)
        return Distributed;
    if (!look.alignment || !look.rightToLeft)
        return {};
    return (*look.alignment == Alignment::End) != *look.rightToLeft ? Right : Left;
}

// In the order of the page with the borders.
constexpr std::optional<Border> ParagraphProps::* borderSides[] = {
    &ParagraphProps::borderTop, &ParagraphProps::borderBottom, &ParagraphProps::borderStart,
    &ParagraphProps::borderEnd, &ParagraphProps::borderBetween};

// The number for a rule: lines, or points.
double numberOf(const LineSpacing& spacing) {
    return spacing.rule == LineSpacingRule::Multiple ? static_cast<double>(spacing.value) / 240
                                                     : toPoints(spacing.value);
}

} // namespace

ParagraphDialog::ParagraphDialog(const Document& document, const TextLook& look, QWidget* parent)
    : FieldDialog(tr("Paragraph"), parent), look_(look) {
    auto* parts = new QTabWidget;
    parts->setAccessibleName(tr("Parts"));
    parts->addTab(makeSpacing(), tr("Indents and Spacing"));
    tabs_ = new TabStopsPage(look.paragraph.tabs, look.paragraph.rightToLeft.value_or(false));
    parts->addTab(tabs_, tr("Tab Stops"));
    // The distances are those of Word.
    const ParagraphProps& now = look.paragraph;
    borders_ = new BordersPage({{tr("&Above"), now.borderTop, fromPoints(1)},
                                {tr("&Below"), now.borderBottom, fromPoints(1)},
                                {tr("Be&fore the text"), now.borderStart, fromPoints(4)},
                                {tr("Af&ter the text"), now.borderEnd, fromPoints(4)},
                                {tr("Bet&ween paragraphs"), now.borderBetween, fromPoints(1)}},
                               now.shading);
    parts->addTab(borders_, tr("Borders and Shading"));
    preview_ = new LookPreview(document, 450);
    column().addWidget(parts);
    column().addWidget(preview_);
    addButtons();
    connect(tabs_, &TabStopsPage::refused, this,
            [this] { complain(tabs_->position().rule(), &tabs_->position()); });
    connect(tabs_, &TabStopsPage::changed, this, &ParagraphDialog::showSample);
    watchFields();
    connect(this, &ParagraphDialog::changed, this, &ParagraphDialog::showSample);
    showSample();
    alignment_->setFocus();
}

QWidget* ParagraphDialog::makeSpacing() {
    const ParagraphProps& look = look_.paragraph;
    const LengthUnit unit = usualUnit();
    const auto number = [](const QString& name, std::optional<Emu> now, double emu, Emu least) {
        return new NumberField(name, static_cast<double>(least) / emu, static_cast<double>(maxLength) / emu,
                               emu == point ? 1 : 0.25,
                               now ? std::optional(static_cast<double>(*now) / emu) : std::nullopt);
    };
    alignment_ = new ChoiceBox(tr("Alignment"),
                               {tr("Left"), tr("Center"), tr("Right"), tr("Justified"), tr("Distributed")},
                               sideOf(look));
    before_ = number(tr("Indent before the text"), look.indentStart, unit.emu, -maxLength);
    after_ = number(tr("Indent after the text"), look.indentEnd, unit.emu, -maxLength);
    firstLine_ = number(tr("Indent of the first line"), look.indentFirstLine, unit.emu, -maxLength);
    above_ = number(tr("Space before"), look.spaceBefore, point, 0);
    below_ = number(tr("Space after"), look.spaceAfter, point, 0);
    isTight_ = new CheckField(tr("No space between paragraphs of the sa&me style"), look.contextualSpacing);
    const std::optional<LineSpacing>& spacing = look.lineSpacing;
    rule_ = new ChoiceBox(tr("Line spacing"), {tr("Multiple"), tr("At least"), tr("Exactly")},
                          spacing ? std::optional(static_cast<int>(spacing->rule)) : std::nullopt);
    spacing_ = new NumberField(tr("Line spacing value"), 0, 0, 1,
                               spacing ? std::optional(numberOf(*spacing)) : std::nullopt);
    keepsNext_ = new CheckField(tr("&Keep with the next paragraph"), look.keepWithNext);
    keepsLines_ = new CheckField(tr("Keep &lines together"), look.keepLinesTogether);
    startsPage_ = new CheckField(tr("Pa&ge break before"), look.pageBreakBefore);
    keepsPairs_ = new CheckField(tr("&No single lines at the top or bottom of a page"), look.widowControl);

    auto* unitOfSpacing = new QLabel;
    const auto setRange = [this, unitOfSpacing](int rule) {
        const bool isMultiple = rule == static_cast<int>(LineSpacingRule::Multiple);
        spacing_->setEnabled(rule >= 0);
        unitOfSpacing->setText(rule < 0 ? QString() : isMultiple ? tr("lines") : tr("pt"));
        if (isMultiple)
            spacing_->setRange(0.06, 132); // as in Word
        else
            spacing_->setRange(rule == static_cast<int>(LineSpacingRule::Exactly) ? 0.7 : 0,
                               toPoints(maxLength));
    };
    setRange(rule_->currentIndex());
    connect(rule_, &QComboBox::currentIndexChanged, this,
            [this, setRange, isLines = rule_->currentIndex() <= 0](int rule) mutable {
                setRange(rule);
                if (const bool isMultiple = rule == 0; isMultiple != isLines || !spacing_->number()) {
                    spacing_->setText(isMultiple ? QStringLiteral("1") : QStringLiteral("12"));
                    isLines = isMultiple;
                }
            });

    const auto newForm = [](QGroupBox* box) {
        auto* form = new QFormLayout(box);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        return form;
    };
    auto* indents = new QGroupBox(tr("Indents (%1)").arg(unit.name));
    QFormLayout* indentForm = newForm(indents);
    indentForm->addRow(tr("&Before the text:"), before_);
    indentForm->addRow(tr("Af&ter the text:"), after_);
    indentForm->addRow(tr("&First line:"), firstLine_);
    firstLine_->setToolTip(tr("Less than 0 lets the first line hang out"));
    auto* spaces = new QGroupBox(tr("Spacing"));
    QFormLayout* spaceForm = newForm(spaces);
    spaceForm->addRow(tr("B&efore (pt):"), above_);
    spaceForm->addRow(tr("Afte&r (pt):"), below_);
    auto* rule = new QHBoxLayout;
    rule->addWidget(rule_, 1);
    rule->addWidget(spacing_);
    rule->addWidget(unitOfSpacing);
    auto* ruleLabel = new QLabel(tr("L&ine spacing:"));
    ruleLabel->setBuddy(rule_);
    spaceForm->addRow(ruleLabel, rule);

    auto* page = new QWidget;
    auto* all = new QVBoxLayout(page);
    auto* top = new QFormLayout;
    top->addRow(tr("&Alignment:"), alignment_);
    all->addLayout(top);
    auto* row = new QHBoxLayout;
    row->addWidget(indents, 1);
    row->addWidget(spaces, 1);
    all->addLayout(row);
    for (CheckField* each : {isTight_, keepsNext_, keepsLines_, startsPage_, keepsPairs_})
        all->addWidget(each);
    return page;
}

void ParagraphDialog::accept() {
    if (tabs_->finish())
        FieldDialog::accept();
}

// ---- The answers ----

std::optional<PageSide> ParagraphDialog::side() const {
    const std::optional<int> chosen = alignment_->changed();
    if (chosen == Left)
        return PageSide::Left;
    return chosen == Right ? std::optional(PageSide::Right) : std::nullopt;
}

ParagraphPropsPatch ParagraphDialog::patch() const {
    ParagraphPropsPatch result;
    const std::optional<int> alignment = alignment_->changed();
    if (alignment == Center || alignment == Justified || alignment == Distributed)
        result.set(&ParagraphProps::alignment, *alignment == Center      ? Alignment::Center
                                               : *alignment == Justified ? Alignment::Justify
                                                                         : Alignment::Distribute);
    const auto setLength = [&result](std::optional<Emu> ParagraphProps::* side, const NumberField& field,
                                     double emu) {
        const std::optional<double> length = field.changed();
        if (length)
            result.set(side, std::llround(*length * emu));
        return length.has_value();
    };
    const double unit = usualUnit().emu;
    setLength(&ParagraphProps::indentStart, *before_, unit);
    setLength(&ParagraphProps::indentEnd, *after_, unit);
    setLength(&ParagraphProps::indentFirstLine, *firstLine_, unit);
    if (setLength(&ParagraphProps::spaceBefore, *above_, point))
        result.set(&ParagraphProps::spaceBeforeAuto, false);
    if (setLength(&ParagraphProps::spaceAfter, *below_, point))
        result.set(&ParagraphProps::spaceAfterAuto, false);
    const std::optional<double> number = spacing_->number();
    if (const std::optional<int> chosen = rule_->chosen();
        number && chosen && (rule_->changed() || spacing_->isChanged())) {
        const auto rule = static_cast<LineSpacingRule>(*chosen);
        const double unitOfRule = rule == LineSpacingRule::Multiple ? 240 : point;
        result.set(&ParagraphProps::lineSpacing, LineSpacing{rule, std::llround(*number * unitOfRule)});
    }
    for (const auto& [field, check] : {std::pair{&ParagraphProps::contextualSpacing, isTight_},
                                       std::pair{&ParagraphProps::keepWithNext, keepsNext_},
                                       std::pair{&ParagraphProps::keepLinesTogether, keepsLines_},
                                       std::pair{&ParagraphProps::pageBreakBefore, startsPage_},
                                       std::pair{&ParagraphProps::widowControl, keepsPairs_}})
        if (const std::optional<bool> isOn = check->changed())
            result.set(field, *isOn);
    std::size_t line = 0;
    for (const auto side : borderSides)
        if (const std::optional<Border> border = borders_->changed(line++))
            result.set(side, *border);
    if (const std::optional<Shading> shading = borders_->shading())
        result.set(&ParagraphProps::shading, *shading);
    return result;
}

// Where the paragraphs have different borders, each keeps what the user has not touched.
Transaction ParagraphDialog::changeMixedBorders(const EditContext& context) const {
    StyleResolver resolver;
    return changeParagraphs(
        context, UndoLabel::ParagraphFormat, [&](const Paragraph& paragraph, const TablePlace& place) {
            const Ref<ParagraphProps> shown = resolver.paragraph(context.document, paragraph.props, place);
            ParagraphProps result = *paragraph.props;
            for (std::size_t line = 0; const auto side : borderSides)
                if (const std::optional<Border> border =
                        borders_->changedPart(line++, ((*shown).*side).value_or(Border())))
                    result.*side = border;
            return result;
        });
}

Result<Transaction> ParagraphDialog::change(const EditContext& context) const {
    std::vector<Command> commands{
        [this](const EditContext& now) { return applyParagraphProps(now, patch()); }};
    if (borders_->hasChangedParts())
        commands.emplace_back([this](const EditContext& now) { return changeMixedBorders(now); });
    if (const std::optional<PageSide> chosen = side())
        commands.emplace_back([chosen](const EditContext& now) { return alignTo(now, *chosen); });
    if (std::vector<TabStop> stops = tabs_->changes(); !stops.empty())
        commands.emplace_back(
            [stops = std::move(stops)](const EditContext& now) { return changeTabStops(now, stops); });
    return inOneStep(context, commands);
}

ParagraphProps ParagraphDialog::applied(const ParagraphProps& props) const {
    ParagraphProps result = patch().applied(props);
    if (const std::optional<PageSide> chosen = side())
        result.alignment = (*chosen == PageSide::Right) != look_.paragraph.rightToLeft.value_or(false)
                               ? Alignment::End
                               : Alignment::Start;
    if (const std::vector<TabStop> stops = tabs_->changes(); !stops.empty())
        result.tabs = withTabStops(result.tabs.value_or(std::vector<TabStop>{}), stops);
    return result;
}

void ParagraphDialog::showSample() {
    LookPreview::Sample sample{
        tr("The quick brown fox jumps over the lazy dog, and while it does so, the dog goes on sleeping in "
           "the sun as if nothing had happened, because it has seen this fox often enough before."),
        applied(look_.paragraph),
        {}};
    sample.paragraph.pageBreakBefore = false;
    if (sample.paragraph.tabs && !sample.paragraph.tabs->empty())
        sample.text = tr("One\ttwo\tthree\tfour") + QChar('\n') + sample.text;
    LookPreview::Sample around{tr("The paragraph before or after this one."), {}, {}};
    around.run.color = Color{false, 0x808080};
    preview_->show({around, sample, around});
}

} // namespace de

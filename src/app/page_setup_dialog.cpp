#include "app/page_setup_dialog.h"

#include "app/number_text.h"
#include "layout/empty_page.h"
#include "layout/region.h"

#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace de {

namespace {

constexpr Emu leastRoom = fromPoints(36); // for text, in each direction

struct Paper {
    const char* name;
    Emu width, height;
};
constexpr Emu mm(int count) { return Emu{36'000} * count; }
constexpr Paper papers[] = {
    {QT_TRANSLATE_NOOP("de::PageSetupDialog", "A4"), mm(210), mm(297)},
    {QT_TRANSLATE_NOOP("de::PageSetupDialog", "Letter"), fromPoints(612), fromPoints(792)},
    {QT_TRANSLATE_NOOP("de::PageSetupDialog", "Legal"), fromPoints(612), fromPoints(1008)},
    {QT_TRANSLATE_NOOP("de::PageSetupDialog", "A3"), mm(297), mm(420)},
    {QT_TRANSLATE_NOOP("de::PageSetupDialog", "A5"), mm(148), mm(210)}};

// In whichever direction. Files round to twentieths of a point.
std::optional<int> paperOf(Emu width, Emu height) {
    const auto [narrow, wide] = std::minmax(width, height);
    for (int i = 0; const Paper& each : papers) {
        if (std::abs(each.width - narrow) <= fromPoints(0.5) &&
            std::abs(each.height - wide) <= fromPoints(0.5))
            return i;
        ++i;
    }
    return {};
}

double inUnits(Emu length) { return static_cast<double>(length) / usualUnit().emu; }
Emu fromUnits(double length) { return std::llround(length * usualUnit().emu); }

// Whether there is a usable place for text, and headers begin in the half of the page that is theirs.
bool hasRoom(const SectionProps& section, bool isAcross) {
    constexpr Emu usual = fromPoints(72); // as layout takes it
    const PageLayout page = emptyPage(section);
    if (isAcross)
        return page.width - std::abs(section.marginLeft.value_or(usual)) -
                   std::abs(section.marginRight.value_or(usual)) - section.gutter.value_or(0) >=
               leastRoom;
    return page.height - std::abs(section.marginTop.value_or(usual)) -
               std::abs(section.marginBottom.value_or(usual)) >=
           leastRoom;
}
bool hasHeaderRoom(const SectionProps& section) {
    const Emu half = emptyPage(section).height / 2;
    return section.marginHeader.value_or(0) < half && section.marginFooter.value_or(0) < half;
}

// A page with grey lines for the text.
class PagePreview : public QWidget {
public:
    explicit PagePreview(QWidget* parent) : QWidget(parent) { setFixedSize(150, 170); }
    void show(const SectionProps& section) {
        section_ = section;
        update();
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        const PageLayout page = emptyPage(section_);
        const double wide = toPoints(page.width), high = toPoints(page.height);
        const double scale = std::min((width() - 10) / wide, (height() - 10) / high);
        const QRectF paper((width() - wide * scale) / 2, (height() - high * scale) / 2, wide * scale,
                           high * scale);
        QPainter painter(this);
        painter.fillRect(paper, Qt::white);
        painter.setPen(palette().color(QPalette::Mid));
        painter.drawRect(paper);
        const Rect& body = page.body.rect;
        const QRectF text(paper.left() + toPoints(body.x) * scale, paper.top() + toPoints(body.y) * scale,
                          toPoints(body.width) * scale, toPoints(body.height) * scale);
        painter.setPen(Qt::lightGray);
        for (int line = 0; line < static_cast<int>(text.height() / 5); ++line) {
            const double y = text.top() + 2 + 5 * line;
            painter.drawLine(QPointF(text.left(), y), QPointF(text.right(), y));
        }
        painter.setPen(QPen(palette().color(QPalette::Highlight), 1, Qt::DashLine));
        painter.drawRect(text);
    }

private:
    SectionProps section_;
};

} // namespace

PageSetupDialog::PageSetupDialog(const EditContext& context, std::optional<std::size_t> section,
                                 QWidget* parent)
    : FieldDialog(tr("Page Setup"), parent), context_(context), section_(section),
      look_(sectionLookOf(context, SectionScope::Selected, section)) {
    auto* form = new QFormLayout;
    QStringList names;
    for (const Paper& each : papers)
        names += tr(each.name);
    names += tr("Own size");
    paper_ = new ChoiceBox(tr("Paper"), names, {});
    form->addRow(tr("&Paper:"), paper_);
    const LengthUnit unit = usualUnit();
    const auto withUnit = [&unit](QWidget* field) {
        auto* line = new QHBoxLayout;
        line->addWidget(field);
        line->addWidget(new QLabel(unit.name));
        line->addStretch(1);
        return line;
    };
    const auto addTo = [&](const QString& text, QWidget* field) {
        auto* label = new QLabel(text);
        label->setBuddy(field);
        form->addRow(label, withUnit(field));
    };
    const auto sizeField = [](const QString& name) {
        return new NumberField(name, inUnits(fromPoints(72)), inUnits(maxLength), 0.25, {});
    };
    width_ = sizeField(tr("Paper width"));
    height_ = sizeField(tr("Paper height"));
    addTo(tr("&Width:"), width_);
    addTo(tr("H&eight:"), height_);
    direction_ = new ChoiceBox(tr("Direction of the paper"), {tr("Portrait"), tr("Landscape")}, {});
    form->addRow(tr("&Direction:"), direction_);
    const auto add = [&](const QString& text, const QString& name, std::optional<Emu> SectionProps::* which) {
        lengths_.push_back(addLength(name, which));
        addTo(text, lengths_.back().field);
    };
    add(tr("&Top margin:"), tr("Top margin"), &SectionProps::marginTop);
    add(tr("&Bottom margin:"), tr("Bottom margin"), &SectionProps::marginBottom);
    add(tr("&Left margin:"), tr("Left margin"), &SectionProps::marginLeft);
    add(tr("&Right margin:"), tr("Right margin"), &SectionProps::marginRight);
    add(tr("&Header from the edge:"), tr("Header from the edge"), &SectionProps::marginHeader);
    add(tr("&Footer from the edge:"), tr("Footer from the edge"), &SectionProps::marginFooter);
    const Selection& selection = context.selection;
    const bool areMany = !section && sectionAt(context.document, selection.anchor) !=
                                         sectionAt(context.document, selection.head);
    scope_ = new ChoiceBox(tr("Apply to"),
                           {areMany ? tr("Selected sections") : tr("This section"), tr("Whole document")}, 0);
    form->addRow(tr("&Apply to:"), scope_);

    showSize();
    showPaper();
    auto* preview = new PagePreview(this);
    preview->setAccessibleName(tr("Preview"));
    auto* parts = new QHBoxLayout;
    parts->addLayout(form);
    parts->addWidget(preview, 0, Qt::AlignTop);
    column().addLayout(parts);
    addButtons();
    // Before the fields are watched, so that the preview has all of them.
    connect(paper_, &QComboBox::activated, this, &PageSetupDialog::choosePaper);
    connect(direction_, &QComboBox::activated, this, &PageSetupDialog::turn);
    connect(width_, &QLineEdit::textEdited, this, [this] { takeLength(SizeStep::Kind::Width, *width_); });
    connect(height_, &QLineEdit::textEdited, this, [this] { takeLength(SizeStep::Kind::Height, *height_); });
    watchFields();
    const auto refresh = [this, preview] { preview->show(changed(look_)); };
    connect(this, &FieldDialog::changed, preview, refresh);
    refresh();
    paper_->setFocus();
}

PageSetupDialog::Length PageSetupDialog::addLength(const QString& name,
                                                   std::optional<Emu> SectionProps::* which) {
    const std::optional<Emu>& now = look_.*which;
    return {which, new NumberField(name, 0, inUnits(maxLength), 0.25,
                                   now ? std::optional(inUnits(*now)) : std::nullopt)};
}

// ---- The size ----

std::pair<std::optional<Emu>, std::optional<Emu>> PageSetupDialog::size() const {
    std::optional<Emu> width = look_.pageWidth, height = look_.pageHeight;
    for (const SizeStep& step : sizeSteps_) {
        if (step.kind == SizeStep::Kind::Width)
            width = step.length;
        else if (step.kind == SizeStep::Kind::Height)
            height = step.length;
        else if (!width || !height)
            width = height = std::nullopt; // which one is which differs from section to section
        else if ((*width > *height) != step.isLandscape)
            std::swap(width, height);
    }
    return {width, height};
}

void PageSetupDialog::showSize() {
    const auto [width, height] = size();
    width_->setText(width ? numberText(inUnits(*width)) : QString());
    height_->setText(height ? numberText(inUnits(*height)) : QString());
}

void PageSetupDialog::showPaper() {
    const auto [width, height] = size();
    const QSignalBlocker noPaper(paper_), noDirection(direction_);
    const bool isKnown = width && height;
    paper_->setCurrentIndex(isKnown ? paperOf(*width, *height).value_or(paper_->count() - 1) : -1);
    if (isKnown)
        direction_->setCurrentIndex(*width > *height ? 1 : 0);
}

void PageSetupDialog::choosePaper() {
    const auto index = static_cast<std::size_t>(std::max(paper_->currentIndex(), 0));
    if (index >= std::size(papers)) {
        width_->setFocus();
        width_->selectAll();
        return;
    }
    const Paper& paper = papers[index];
    const bool isTurned = direction_->currentIndex() == 1;
    sizeSteps_ = {{SizeStep::Kind::Width, isTurned ? paper.height : paper.width},
                  {SizeStep::Kind::Height, isTurned ? paper.width : paper.height}};
    showSize();
    showPaper();
}

void PageSetupDialog::turn() {
    sizeSteps_.push_back({SizeStep::Kind::Turn, 0, direction_->currentIndex() == 1});
    showSize();
    showPaper();
}

// Each key gives another number; only the last one since the paper was turned counts.
void PageSetupDialog::takeLength(SizeStep::Kind kind, const NumberField& field) {
    const auto turned =
        std::ranges::find(sizeSteps_.rbegin(), sizeSteps_.rend(), SizeStep::Kind::Turn, &SizeStep::kind);
    const auto old = std::ranges::find(turned.base(), sizeSteps_.end(), kind, &SizeStep::kind);
    if (old != sizeSteps_.end())
        sizeSteps_.erase(old);
    if (const std::optional<double> number = field.number())
        sizeSteps_.push_back({kind, fromUnits(*number)});
    showPaper();
}

// ---- What comes of it ----

SectionScope PageSetupDialog::scope() const {
    return scope_->chosen() == 1 ? SectionScope::Document : SectionScope::Selected;
}

// Each section keeps what the user has not touched, also of its size.
SectionProps PageSetupDialog::changed(SectionProps section) const {
    const PageLayout page = emptyPage(section);
    Emu width = page.width, height = page.height;
    for (const SizeStep& step : sizeSteps_) {
        if (step.kind == SizeStep::Kind::Width)
            width = step.length;
        else if (step.kind == SizeStep::Kind::Height)
            height = step.length;
        else if ((width > height) != step.isLandscape)
            std::swap(width, height);
    }
    if (width != page.width || height != page.height) {
        section.pageWidth = width;
        section.pageHeight = height;
        section.landscape = width > height;
    }
    for (const auto& [which, field] : lengths_)
        if (const std::optional<double> length = field->changed())
            section.*which = fromUnits(*length);
    return section;
}

Transaction PageSetupDialog::change(const EditContext& context) const {
    return applySectionProps(
        context, [this](const SectionProps& section) { return changed(section); }, scope(), section_);
}

void PageSetupDialog::accept() {
    const auto [width, height] = size();
    for (const auto& [field, isKnown] : {std::pair(width_, width), std::pair(height_, height)})
        if (!field->number() && !(field->text().isEmpty() && !isKnown)) {
            complain(field->rule(), field);
            return;
        }
    const std::vector<SectionEnd> before = sectionsOf(context_.document);
    const Result<Document> after = applyToCopy(context_.document, change(context_));
    if (!after.ok()) {
        complain(QString::fromStdString(after.error().message), paper_);
        return;
    }
    const std::vector<SectionEnd> sections = sectionsOf(after.value());
    for (std::size_t i = 0; i < sections.size(); ++i) {
        const SectionProps& now = *sections[i].props;
        if (now == *before[i].props)
            continue;
        if (!hasRoom(now, true) || !hasRoom(now, false)) {
            const bool isAcross = !hasRoom(now, true);
            const QString text = isAcross ? tr("The left and right margins leave no room for text.")
                                          : tr("The top and bottom margins leave no room for text.");
            complain(text, lengths_[isAcross ? 2 : 0].field);
            return;
        }
        if (!hasHeaderRoom(now)) {
            complain(tr("Headers and footers must begin less than half a page from the edge."),
                     lengths_[4].field);
            return;
        }
    }
    FieldDialog::accept();
}

} // namespace de

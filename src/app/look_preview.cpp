#include "app/look_preview.h"

#include "core/text/legal_text.h"
#include "layout/derived_data.h"
#include "layout/page_builder.h"
#include "platform/qt_text_shaper.h"

#include <QPainter>

#include <cstdint>

namespace de {

LookPreview::LookPreview(const Document& document, double paperWidth, QWidget* parent)
    : QWidget(parent), document_(document), paperWidth_(paperWidth), shaper_(makeQtTextShaper()) {
    setAccessibleName(tr("Preview"));
    setFixedHeight(140);
    setMinimumWidth(380);
}

LookPreview::~LookPreview() = default;

void LookPreview::show(const Document& document, const std::vector<Sample>& samples) {
    document_.styles = document.styles;
    document_.numbering = document.numbering;
    Document shown;
    shown.styles = document.styles;
    shown.numbering = document.numbering;
    std::vector<Block> blocks;
    for (const Sample& sample : samples) {
        Paragraph made;
        made.id = {blocks.size() + 1};
        made.text = legalText(sample.text.toStdU16String());
        made.props = std::make_shared<const ParagraphProps>(sample.paragraph);
        const auto look = std::make_shared<const RunProps>(sample.run);
        if (!made.text.empty()) {
            Run run;
            run.end = static_cast<std::uint32_t>(made.text.size());
            run.props = look;
            made.runs.push_back(std::move(run));
        }
        made.mark.props = look;
        blocks.emplace_back(std::make_shared<const Paragraph>(std::move(made)));
    }
    const Story story{{1}, StoryKind::Body, BlockList(std::move(blocks)), {}};
    shown.stories = std::make_shared<const StoryMap>(std::vector{std::make_shared<const Story>(story)});
    SectionProps paper;
    paper.pageWidth = fromPoints(paperWidth_);
    paper.pageHeight = fromPoints(paperWidth_);
    paper.marginTop = paper.marginBottom = paper.marginLeft = paper.marginRight =
        fromPoints(paperWidth_ / 30);
    paper.marginHeader = paper.marginFooter = Emu{0};
    shown.finalSection = std::make_shared<const SectionProps>(std::move(paper));
    page_ = layoutAll(shown, computeDerivedData(shown), *shaper_).pages.front();
    update();
}

void LookPreview::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.fillRect(rect(), Qt::white);
    painter.save();
    painter.scale(width() / paperWidth_, width() / paperWidth_);
    if (page_)
        painter_.paint(painter, *page_);
    painter.restore();
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
}

} // namespace de

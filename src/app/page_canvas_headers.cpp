// The part of PageCanvas that edits headers and footers.
#include "app/one_step.h"
#include "app/page_canvas.h"
#include "app/selection_ends.h"
#include "core/commands/notes.h"
#include "core/edit/block_path.h"
#include "layout/empty_page.h"
#include "layout/running_stories.h"

#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPalette>

#include <algorithm>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace de {

namespace {

constexpr std::size_t allPages = std::numeric_limits<std::size_t>::max();

StoryKind storyKind(RegionKind kind) {
    return kind == RegionKind::Footer ? StoryKind::Footer : StoryKind::Header;
}
const Region& regionOf(const PageLayout& page, RegionKind kind) {
    return kind == RegionKind::Footer ? page.footer : page.header;
}

// Null for the body, and for what is on no page.
Ref<Story> headerWith(const Document& document, BlockId block) {
    const std::optional<BlockPath> path = findNode(document, block);
    const bool isOne =
        path && (path->story->kind == StoryKind::Header || path->story->kind == StoryKind::Footer);
    return isOne ? path->story : nullptr;
}

Position startOf(const Leaves& leaves) {
    const auto first =
        std::ranges::find_if(leaves.all, [](const Leaf& leaf) { return leaf.paragraph != nullptr; });
    return first == leaves.all.end() ? Position{} : Position{first->id(), 0};
}

// Whether a header or footer shows at all on the page: that it has, or a new one.
bool hasRoom(const LayoutState& state, std::size_t page, RegionKind kind) {
    if (page >= state.roles.size())
        return false;
    LayoutState::Role role = state.roles[page];
    Ref<RunningStory>& wanted = kind == RegionKind::Footer ? role.footer : role.header;
    if (!wanted) {
        RunningStory line;
        line.story = emptyOf<Story>();
        line.height = fromPoints(1);
        wanted = std::make_shared<const RunningStory>(std::move(line));
    }
    const Ref<SectionProps>& section = state.leaves->sections[role.section];
    PageLayout empty = emptyPage(*section);
    empty.start.section = section;
    RunningStories::makeRoom(empty, role);
    return regionOf(empty, kind).rect.height > 0;
}

} // namespace

// ---- Which one ----

bool PageCanvas::isHere(const PageArea& area) const {
    return edited_ ? area.kind == edited_->area.kind && area.story == edited_->area.story
                   : area.kind == RegionKind::Body || area.kind == RegionKind::Note;
}

bool PageCanvas::isHere(std::size_t page, RegionKind kind) const {
    const bool isText = kind == RegionKind::Body || kind == RegionKind::Note;
    if (!edited_ || isText)
        return !edited_ && isText;
    const std::vector<Ref<PageLayout>>& pages = session_.layout().state().pages;
    return page < pages.size() && regionOf(*pages[page], kind).story == edited_->area.story;
}

// After each change of the document or the selection: that says which header is edited. Or it leaves one that
// no page shows any more.
void PageCanvas::followSelection() {
    const Selection& selection = session_.editor().selection();
    const Ref<Story> story = headerWith(session_.editor().document(), selection.head.block);
    const std::optional<EditedPart> before = edited_;
    if (!story) {
        bodySelection_ = selection;
        edited_.reset();
    } else {
        const RegionKind kind = story->kind == StoryKind::Footer ? RegionKind::Footer : RegionKind::Header;
        const std::size_t wanted = edited_ ? edited_->page : currentPage();
        LayoutController& layout = session_.layout();
        layout.ensurePage(wanted);
        const auto find = [&]() -> std::optional<std::size_t> {
            const std::vector<Ref<PageLayout>>& pages = layout.state().pages;
            std::optional<std::size_t> closest;
            const auto distance = [wanted](std::size_t page) {
                return page > wanted ? page - wanted : wanted - page;
            };
            for (std::size_t page = 0; page < pages.size(); ++page)
                if (regionOf(*pages[page], kind).story == story->id &&
                    (!closest || distance(page) < distance(*closest)))
                    closest = page;
            return closest;
        };
        std::optional<std::size_t> page = find();
        if (!page) {
            layout.ensurePage(allPages);
            page = find();
        }
        if (!page) {
            leaveHeader();
            return;
        }
        const LayoutState::Role& role = layout.state().roles[*page];
        edited_ = EditedPart{*page, {kind, role.section, role.part, story->id}};
    }
    if (edited_ == before)
        return;
    viewport()->update();
    setAccessibleDescription(editedName());
}

bool PageCanvas::leaveNote() {
    const Document& document = session_.editor().document();
    const Ref<Story> note = noteAround(document, session_.editor().selection().head.block);
    const std::optional<Position> reference = note ? referenceTo(document, note->id) : std::nullopt;
    if (!reference)
        return false;
    endComposition();
    const Position behind{reference->block, reference->offset + 1};
    select(behind, {behind, Affinity::Before}, true);
    return true;
}

void PageCanvas::leaveHeader() {
    endComposition();
    edited_.reset();
    if (!session_.editor().setSelection(bodySelection_).ok()) {
        const Position start = startOf(Leaves(session_.editor().document()));
        if (!session_.editor().setSelection({start, start}).ok())
            return;
    }
    affinity_ = Affinity::After;
    wantedX_.reset();
    setAccessibleDescription({});
    viewport()->update();
    showCaret(false);
}

// The one that the page shows after what the command does, in one undo step with that: a new one if there is
// none.
bool PageCanvas::editShown(const Command& command, std::size_t page, RegionKind kind) {
    const std::vector<LayoutState::Role>& roles = session_.layout().state().roles;
    if (page >= roles.size())
        return false;
    const std::size_t section = roles[page].section;
    const bool isFirst = page == 0 || roles[page - 1].last != section;
    const bool isEven = roles[page].number % 2 == 0;
    const bool wasEditing = edited_.has_value() && command;
    const auto go = [=, this](const EditContext& now) -> Result<Transaction> {
        const std::vector<SectionEnd> sections = sectionsOf(now.document);
        const bool hasFirst =
            section < sections.size() && sections[section].props->differentFirstPage.value_or(false);
        const PagePart part = isFirst && hasFirst                                  ? PagePart::First
                              : isEven && now.document.settings->evenAndOddHeaders ? PagePart::Even
                                                                                   : PagePart::Default;
        const std::optional<StoryId> shown = headerFooterOf(now.document, section, storyKind(kind), part);
        const Ref<Story> story = shown ? now.document.stories->find(*shown) : nullptr;
        if (!story && wasEditing && !headerWith(now.document, now.selection.head.block)) {
            Transaction back; // linked to nothing: what was edited is gone
            back.selectionAfter = bodySelection_;
            return back;
        }
        if (!story) {
            Result<HeaderFooterEdit> made = editHeaderFooter(now, section, storyKind(kind), part);
            if (!made.ok())
                return made.error();
            return std::move(made.value().transaction);
        }
        Transaction result;
        const Ref<Story> current = headerWith(now.document, now.selection.head.block);
        const Position start = startOf(Leaves(*story, now.document.finalSection));
        result.selectionAfter = current == story ? now.selection : Selection{start, start};
        return result;
    };
    const std::optional<EditedPart> before = std::exchange(edited_, EditedPart{page, {kind, section}});
    std::vector<Command> commands{go};
    if (command)
        commands.insert(commands.begin(), command);
    if (run([&commands](const EditContext& now) { return inOneStep(now, commands); }))
        return true;
    edited_ = before;
    return false;
}

void PageCanvas::changeHeaders(const Command& command) {
    if (edited_)
        editShown(command, edited_->page, edited_->area.kind);
}

void PageCanvas::editHeader(RegionKind kind) {
    if (edited_ && edited_->area.kind == kind)
        return;
    std::size_t page = currentPage();
    const auto [first, last] = visiblePages();
    if (edited_)
        page = edited_->page;
    else if (caretRect_ && caretRect_->page >= first && caretRect_->page < last)
        page = caretRect_->page;
    editHeader(kind, page, {});
}

// Goes to the place, if there is one, or else to the start.
void PageCanvas::editHeader(RegionKind kind, std::size_t page, const std::optional<Point>& at) {
    endComposition();
    session_.layout().ensurePage(page);
    if (!hasRoom(session_.layout().state(), page, kind)) { // asked first, as a refusal changes nothing
        Q_EMIT message(kind == RegionKind::Header ? tr("This page has no room for a header.")
                                                  : tr("This page has no room for a footer."));
        return;
    }
    if (!editShown({}, page, kind))
        return;
    if (const auto caret = at ? Geometry(session_.layout().state()).hitTest(page, *at, kind) : std::nullopt)
        select(caret->position, *caret, false);
}

std::optional<EditedPart> PageCanvas::areaUnder(QPointF at) {
    session_.layout().ensurePage(placeAt(at).page);
    const Place place = placeAt(at); // there may be fewer pages now
    const std::optional<PageArea> area = Geometry(session_.layout().state()).areaAt(place.page, place.point);
    return area ? std::optional(EditedPart{place.page, *area}) : std::nullopt;
}

// Typing goes on where the page has no room, and nothing would tell why it does not show.
void PageCanvas::tellCutCaret() {
    const std::vector<Ref<PageLayout>>& pages = session_.layout().state().pages;
    bool isCut = false;
    if (edited_ && edited_->page < pages.size()) {
        const Region& region = regionOf(*pages[edited_->page], edited_->area.kind);
        isCut = region.isCut && (!caretRect_ || caretRect_->rect.y >= region.rect.y + region.rect.height);
    }
    if (isCut)
        Q_EMIT message(edited_->area.kind == RegionKind::Header
                           ? tr("The page has no room for all of this header. The end of it is not shown.")
                           : tr("The page has no room for all of this footer. The end of it is not shown."));
    else if (isCaretCut_)
        Q_EMIT message({});
    isCaretCut_ = isCut;
}

// ---- How it looks ----

QString PageCanvas::editedName() const {
    if (!edited_)
        return {};
    const bool isHeader = edited_->area.kind == RegionKind::Header;
    QString name;
    switch (edited_->area.part) {
    case PagePart::First:
        name = isHeader ? tr("First page header, section %1") : tr("First page footer, section %1");
        break;
    case PagePart::Even:
        name = isHeader ? tr("Even page header, section %1") : tr("Even page footer, section %1");
        break;
    case PagePart::Default:
        name = isHeader ? tr("Header, section %1") : tr("Footer, section %1");
        break;
    }
    return name.arg(edited_->area.section + 1);
}

// What a click does not reach is paler, and a sign says what is edited.
void PageCanvas::drawHeaderState(QPainter& painter, std::size_t page, const PageLayout& layout) {
    const Rect& body = layout.body.rect;
    const QColor pale(255, 255, 255, 150);
    const Emu end = body.y + body.height;
    if (!isHere(page, RegionKind::Header) && layout.header.story != StoryId{})
        painter.fillRect(toViewport(page, {0, 0, layout.width, body.y}), pale);
    if (edited_)
        painter.fillRect(toViewport(page, {0, body.y, layout.width, body.height}), pale);
    if (!isHere(page, RegionKind::Footer) && layout.footer.story != StoryId{})
        painter.fillRect(toViewport(page, {0, end, layout.width, layout.height - end}), pale);
    if (!edited_ || page != edited_->page)
        return;

    const bool isHeader = edited_->area.kind == RegionKind::Header;
    const QRectF whole = pageRect(page);
    const double edge = snapped(toViewport(page, {0, isHeader ? body.y : end, 0, 0}).top());
    const QColor color = palette().color(QPalette::Active, QPalette::Highlight).darker(130);
    painter.setPen(QPen(color, 1, Qt::DashLine));
    painter.drawLine(QPointF(whole.left(), edge), QPointF(whole.right(), edge));
    // On the side of the body, where it covers nothing that is edited, and where few lines reach.
    const QFontMetricsF metrics(font());
    const QString name = editedName();
    const QSizeF size(metrics.horizontalAdvance(name) + 12, metrics.height() + 6);
    const QRectF sign(QPointF(whole.right() - size.width() - 8, isHeader ? edge : edge - size.height()),
                      size);
    painter.setPen(Qt::NoPen);
    painter.fillRect(sign, color);
    painter.setPen(Qt::white);
    painter.setFont(font());
    painter.drawText(sign, Qt::AlignCenter, name);
}

} // namespace de

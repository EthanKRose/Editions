// The part of PageCanvas that moves a picture which is not in the line: by the mouse and by the arrow keys.
#include "app/one_step.h"
#include "app/page_canvas.h"
#include "app/selection_ends.h"
#include "core/commands/images.h"
#include "core/commands/slice.h"
#include "core/commands/text.h"
#include "core/edit/block_path.h"
#include "layout/geometry.h"

#include <QGuiApplication>
#include <QStyleHints>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <utility>
#include <vector>

namespace de {

namespace {

// Where it can be dragged or pushed to: on its page, where it can be reached.
Point onThePage(const PageLayout& page, const Rect& picture, Point corner) {
    return {std::clamp(corner.x, Emu{0}, std::max(page.width - picture.width, Emu{0})),
            std::clamp(corner.y, Emu{0}, std::max(page.height - picture.height, Emu{0}))};
}

// The layout that shows the picture with this corner. A direction in which it does not move keeps what it
// is placed by, such as the margin or the page.
FloatLayout movedTo(const PlacedImage& picture, Point corner) {
    FloatLayout layout = picture.image->layout.value_or(FloatLayout{});
    const Point offset = picture.offsetOf(corner);
    if (corner.x != picture.rect.x)
        layout.horizontal = {FloatOrigin::Column, offset.x, {}};
    if (corner.y != picture.rect.y)
        layout.vertical = {FloatOrigin::Paragraph, offset.y, {}};
    return layout;
}

// Whether the text run of the picture is a tracked change, which a new place in the text would lose.
bool isMarked(const Document& document, Position at) {
    const std::optional<BlockPath> path = findNode(document, at.block);
    if (!path)
        return false;
    const auto& paragraph = std::get<Ref<Paragraph>>(path->levels.front().node);
    const auto run =
        std::ranges::find_if(paragraph->runs, [at](const Run& each) { return each.end > at.offset; });
    return run != paragraph->runs.end() && run->marks;
}

// Whether it is in a field, such as a table of contents, which an update makes anew.
bool isInField(const Document& document, BlockId block) {
    const std::optional<BlockPath> path = findNode(document, block);
    return path && std::ranges::any_of(path->levels, [](const BlockPath::Level& level) {
               return std::holds_alternative<Ref<FieldBlock>>(level.node);
           });
}

// The place, or if it is in a field, the closest one before or behind the field that is on that page.
std::optional<Position> outsideFields(const LayoutState& state, std::size_t page, Position place, Emu y) {
    const Document& document = state.document;
    if (!isInField(document, place.block))
        return place;
    const std::vector<Leaf>& all = state.leaves->all;
    const auto from =
        std::ranges::find_if(all, [&place](const Leaf& leaf) { return leaf.id() == place.block; });
    std::optional<Position> result;
    Emu least = std::numeric_limits<Emu>::max();
    for (const bool isDown : {false, true}) {
        for (std::ptrdiff_t i = from - all.begin(); i >= 0 && i < std::ssize(all); i += isDown ? 1 : -1) {
            const Leaf& leaf = all[static_cast<std::size_t>(i)];
            if (!leaf.paragraph || isInField(document, leaf.id()))
                continue;
            const auto length = static_cast<std::uint32_t>((*leaf.paragraph)->text.size());
            const Position end{leaf.id(), isDown ? 0 : length};
            const std::optional<PageRect> found =
                Geometry(state).caretRect({end, isDown ? Affinity::After : Affinity::Before}, page);
            if (found && found->page == page && std::abs(found->rect.y - y) < least) {
                result = end;
                least = std::abs(found->rect.y - y);
            }
            break;
        }
    }
    return result;
}

// Without the anchors that are only a point: they stay where they are when the picture is cut, and a paste
// would make a second one.
void leaveOutPoints(Slice& slice) {
    const AnchorTable& anchors = *slice.content.anchors;
    std::vector<AnchorRecord> kept;
    for (std::size_t i = 0; i < anchors.size(); ++i)
        if (anchors.anchors()[i].start != anchors.anchors()[i].end)
            kept.push_back(anchors.at(i));
    slice.content.anchors = std::make_shared<const AnchorTable>(std::move(kept));
}

} // namespace

// The selected picture if it is not in the line, on its page. Not one in a note, where it can only be put
// into the line.
std::optional<PageCanvas::OnPage> PageCanvas::selectedFloat() {
    const Editor& editor = session_.editor();
    const std::optional<SelectedImage> selected =
        composition_ ? std::nullopt : selectedImage(editor.document(), editor.selection());
    if (!selected || !selected->image->layout || noteAround(editor.document(), selected->at.block))
        return {};
    session_.layout().ensureLaidOut(selected->at);
    const LayoutState& state = session_.layout().state();
    const std::optional<PageRect> line =
        Geometry(state).caretRect({selected->at, Affinity::After}, nearPage());
    std::vector<std::size_t> near;
    if (picture_)
        near.push_back(picture_->page);
    if (line) // or one beside it: a float can be before its line
        near.insert(near.end(), {line->page, line->page - 1, line->page + 1});
    for (const std::size_t page : near)
        if (page < state.pages.size())
            for (PlacedImage& each : placedImages(*state.pages[page]))
                if (each.at == selected->at && !each.isRepeated && isHere(page, each.region))
                    return OnPage{page, std::move(each)};
    return {};
}

void PageCanvas::startMoving(QPointF at) {
    std::optional<OnPage> found = selectedFloat();
    if (!found)
        return;
    const Rect& rect = found->picture.rect;
    const QPointF grabbed = onPage(found->page, at) - QPointF(toPoints(rect.x), toPoints(rect.y));
    moving_ = Moving{*std::move(found), at, grabbed, false};
}

void PageCanvas::moveTo(QPointF at) {
    pointer_ = at;
    if (!moving_)
        return;
    if (!moving_->isDragged &&
        (at - moving_->from).manhattanLength() < QGuiApplication::styleHints()->startDragDistance())
        return;
    moving_->isDragged = true;
    viewport()->update();
}

// The corner that the dragged picture has on this page.
Point PageCanvas::draggedCorner(std::size_t page) const {
    const QPointF corner = onPage(page, pointer_) - (moving_ ? moving_->grabbed : QPointF());
    return {fromPoints(corner.x()), fromPoints(corner.y())};
}

void PageCanvas::finishMoving(QPointF at) {
    pointer_ = at;
    if (!moving_ || !moving_->isDragged) {
        moving_.reset();
        return;
    }
    viewport()->update(); // without the frame
    const Editor& editor = session_.editor();
    const std::optional<SelectedImage> selected = selectedImage(editor.document(), editor.selection());
    const OnPage source = moving_->on;
    const std::size_t target = placeAt(at).page;
    const bool isSame =
        selected && selected->at == source.picture.at && selected->image == source.picture.image;
    const bool isElsewhere = target != source.page && !edited_ && source.picture.region == RegionKind::Body;
    if (isSame && !isElsewhere)
        place(source, draggedCorner(source.page));
    else if (isSame && !moveToPage(target))
        sayCannotMove();
    moving_.reset();
}

std::optional<std::pair<std::size_t, Point>> PageCanvas::cornerAfter(const Command& command, Position at,
                                                                     std::size_t page) {
    Editor& editor = session_.editor();
    const Result<Transaction> made = command(editor.context());
    const Result<Document> copy = made.ok() ? applyToCopy(editor.document(), made.value()) : made.error();
    if (!copy.ok())
        return {};
    LayoutController& layout = session_.layout();
    layout.showVersion(copy.value());
    layout.ensurePage(page + 1);
    const std::vector<Ref<PageLayout>>& pages = layout.state().pages;
    std::optional<std::pair<std::size_t, Point>> result;
    for (std::size_t i = page == 0 ? 0 : page - 1; i <= page + 1 && i < pages.size() && !result; ++i)
        for (const PlacedImage& each : placedImages(*pages[i]))
            if (each.at == at && !each.isRepeated && !result)
                result = {i, {each.rect.x, each.rect.y}};
    layout.showVersion(editor.document());
    layout.ensurePage(page + 1);
    return result;
}

// An offset counts from where the column and the paragraph are, and the move itself can move them, above all
// beside other pictures. So the result is laid out first, and the offsets are corrected by what it misses.
std::optional<FloatLayout> PageCanvas::aimed(const std::function<Command(const FloatLayout&)>& make,
                                             FloatLayout layout, Position at, std::size_t page,
                                             Point corner) {
    std::optional<FloatLayout> best;
    Emu least = std::numeric_limits<Emu>::max();
    for (int i = 0; i < 3; ++i) { // cut and paste once from nowhere, and two corrections
        const std::optional<std::pair<std::size_t, Point>> got = cornerAfter(make(layout), at, page);
        if (!got || got->first != page)
            break;
        const Point off{corner.x - got->second.x, corner.y - got->second.y};
        const Emu miss = std::abs(off.x) + std::abs(off.y);
        if (miss >= least) // the layout does not let it go there
            break;
        best = layout;
        least = miss;
        if (miss == 0)
            break;
        if (layout.horizontal.origin == FloatOrigin::Column && !layout.horizontal.alignment)
            layout.horizontal.offset += off.x;
        if (layout.vertical.origin == FloatOrigin::Paragraph && !layout.vertical.alignment)
            layout.vertical.offset += off.y;
    }
    return best;
}

void PageCanvas::place(const OnPage& source, Point corner) {
    session_.layout().ensurePage(source.page); // it can be behind an edit that came while dragging
    if (source.page >= session_.layout().state().pages.size())
        return;
    const PageLayout& page = *session_.layout().state().pages[source.page];
    const Point to = onThePage(page, source.picture.rect, corner);
    const auto make = [](const FloatLayout& layout) -> Command {
        return [layout](const EditContext& context) { return setImageLayout(context, layout); };
    };
    const std::optional<FloatLayout> layout =
        aimed(make, movedTo(source.picture, to), source.picture.at.value_or(Position{}), source.page, to);
    if (layout)
        run(make(*layout), caret().affinity);
    else
        sayCannotMove();
}

void PageCanvas::sayCannotMove() {
    Q_EMIT message(tr("Nothing was changed: the picture cannot be moved there."));
}

// Puts the picture into a paragraph of another page, where it was dropped, as one undo step. It is taken out
// and put in as cut and paste do, untracked, as its other changes are. False if that cannot be done.
bool PageCanvas::moveToPage(std::size_t target) {
    if (!moving_)
        return false;
    Editor& editor = session_.editor();
    const PlacedImage& picture = moving_->on.picture;
    const Position at = picture.at.value_or(Position{});
    LayoutController& layout = session_.layout();
    layout.ensurePage(target);
    if (target >= layout.state().pages.size() || isMarked(editor.document(), at))
        return false;
    const Point corner = onThePage(*layout.state().pages[target], picture.rect, draggedCorner(target));
    const Command takeOut = [](const EditContext& context) {
        EditContext untracked = context;
        untracked.tracking = false;
        return deleteSelection(untracked, DeleteUnit::GraphemeAfter);
    };
    // The paragraph is looked for in the document without the picture: cutting it out can pull the text up.
    const Result<Transaction> cut = takeOut(editor.context());
    const Result<Document> without = cut.ok() ? applyToCopy(editor.document(), cut.value()) : cut.error();
    if (!without.ok())
        return false;
    layout.showVersion(without.value());
    layout.ensurePage(target);
    std::optional<Position> place;
    // At the corner of the picture: it then fits below its paragraph, and one wider than a column starts in
    // the column of that paragraph. A page that was only there because of the picture is gone.
    if (const std::optional<Caret> hit = Geometry(layout.state()).hitTest(target, corner))
        place = outsideFields(layout.state(), target, hit->position, corner.y);
    layout.showVersion(editor.document());
    layout.ensurePage(target);
    if (!place)
        return false;
    Slice slice = copySlice(editor.document(), {at, {at.block, at.offset + 1}});
    slice.isAllText = false; // the paragraph that it goes into keeps its look
    leaveOutPoints(slice);
    const Position to = *place;
    const Position behind{to.block, to.offset + 1};
    const auto selecting = [](Selection selection) {
        return [selection](const EditContext&) -> Result<Transaction> {
            Transaction result;
            result.selectionAfter = selection;
            return result;
        };
    };
    FloatLayout inParagraph = picture.image->layout.value_or(FloatLayout{});
    inParagraph.horizontal = {FloatOrigin::Column, 0, {}};
    inParagraph.vertical = {FloatOrigin::Paragraph, 0, {}};
    const auto make = [&](const FloatLayout& placed) -> Command {
        return [&slice, &takeOut, selecting, to, behind, placed](const EditContext& context) {
            EditContext untracked = context;
            untracked.tracking = false;
            Result<Transaction> made = inOneStep(
                untracked,
                {takeOut, selecting({to, to}),
                 [&slice](const EditContext& now) { return pasteSlice(now, slice); }, selecting({to, behind}),
                 [&placed](const EditContext& now) { return setImageLayout(now, placed); }});
            if (made.ok())
                made.value().label = UndoLabel::ImageWrap;
            return made;
        };
    };
    const std::optional<FloatLayout> placed = aimed(make, inParagraph, to, target, corner);
    if (placed)
        run(make(*placed), Affinity::Before); // says itself why, if it fails
    return placed.has_value();
}

// One point, or ten with Shift. Presses that follow one another are one undo step: each names the state that
// the last one left, and the editor joins it to that step only if nothing has happened since.
bool PageCanvas::nudge(int key, bool isFar) {
    const int across = key == Qt::Key_Left ? -1 : key == Qt::Key_Right ? 1 : 0;
    const int down = key == Qt::Key_Up ? -1 : key == Qt::Key_Down ? 1 : 0;
    if (across == 0 && down == 0)
        return false;
    const std::optional<OnPage> found = selectedFloat();
    if (!found)
        return false;
    Editor& editor = session_.editor();
    const Rect& rect = found->picture.rect;
    const Emu step = fromPoints(isFar ? 10 : 1);
    const PageLayout& page = *session_.layout().state().pages.at(found->page);
    const Point corner = onThePage(page, rect, {rect.x + across * step, rect.y + down * step});
    if (corner.x == rect.x && corner.y == rect.y) {
        sayCannotMove();
        return true;
    }
    const Position at = found->picture.at.value_or(Position{});
    const std::optional<StateId> joins =
        nudged_ && nudged_->at == at ? std::optional(nudged_->state) : std::nullopt;
    const auto make = [joins](const FloatLayout& placed) -> Command {
        return [placed, joins](const EditContext& context) {
            Result<Transaction> made = setImageLayout(context, placed);
            if (made.ok())
                made.value().joins = joins;
            return made;
        };
    };
    const std::optional<FloatLayout> layout =
        aimed(make, movedTo(found->picture, corner), at, found->page, corner);
    const StateId before = editor.state();
    if (!layout) {
        sayCannotMove();
        return true;
    }
    if (!run(make(*layout), caret().affinity))
        return true;
    keysSelect_ = false;
    // A press that changes nothing made no step, and there is none to join.
    if (editor.state() == before)
        sayCannotMove();
    else
        nudged_ = Nudged{editor.state(), at};
    // The view goes with the picture, as with the caret.
    if (const std::optional<OnPage> now = selectedFloat())
        scrollTo(toViewport(now->page, now->picture.rect).toAlignedRect());
    return true;
}

// Escape: from a picture beside the text, whose arrow keys move it, back to a caret behind it.
bool PageCanvas::leaveFloat() {
    const std::optional<OnPage> found = selectedFloat();
    if (!found || !found->picture.at)
        return false;
    const Position behind{found->picture.at->block, found->picture.at->offset + 1};
    select(behind, {behind, Affinity::Before}, true);
    return true;
}

} // namespace de

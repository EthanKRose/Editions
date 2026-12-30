#pragma once

#include "core/base/result.h"
#include "core/edit/mapping.h"
#include "core/edit/step.h"
#include "core/model/anchors.h"
#include "core/model/document.h"
#include "core/model/ids.h"
#include "core/model/inline.h"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace de {

// From the anchor, where selecting began, to the head, where the caret is. Equal ends are a caret.
struct Selection {
    Position anchor, head;

    friend bool operator==(const Selection&, const Selection&) = default;
};

// What undo and redo would do, for the UI to put in words: core does not translate. One value per kind of
// command, added with it.
enum class UndoLabel : std::uint8_t {
    Edit, // anything else
    Typing,
    Deletion,
    ParagraphSplit,
    CharacterFormat,
    ParagraphFormat,
    ParagraphStyle,
    CreateStyle,
    ChangeStyle,
    DeleteStyle,
    List,
    Paste,
    InsertTable,
    InsertRows,
    DeleteRows,
    InsertColumns,
    DeleteColumns,
    ColumnWidths,
    TableFormat, // also of rows and cells
    SectionFormat,
    InsertPageBreak,
    InsertSectionBreak,
    HeaderFooter,
    AcceptChanges,
    RejectChanges,
    InsertField,
    InsertImage,
    ResizeImage,
    ImageText,
    Replace,
    ReplaceAll,
    UpdateContents,
    AddComment,
    ReplyToComment,
    ResolveComment,
    ReopenComment,
    DeleteComment,
    InsertFootnote,
    DeleteFootnote,
    InsertColumnBreak,
    Columns,
    ImageWrap,
    ImageOrder,
    MergeCells,
    SplitCell
};

// Which transactions may become one undo step (SPEC 5.3). A command marks what is typing; the Editor checks
// whether it continues the typing before it.
enum class CoalesceKey : std::uint8_t { None, Typing };

// Names one version of the document in an editor. Never reused.
using StateId = Id<struct StateTag>;

// One user action, as a command builds it (SPEC 5.2). Owns its steps. A command with nothing to do returns
// no steps: any step makes the document modified and drops what could be redone.
struct Transaction {
    std::vector<Step> steps;
    std::optional<Selection> selectionAfter; // empty: the selection moves with the text
    UndoLabel label = UndoLabel::Edit;
    CoalesceKey coalesce = CoalesceKey::None;
    Ref<RunProps> typingProps = {}; // set: how the next typed text will look (EditContext::typingProps)
    // Set: it becomes part of the step that made this state, if the document is still as that step left it
    // and that was not saved; else it is a step of its own. For what a held key does.
    std::optional<StateId> joins = {};
};

// What to save, and the name to report to markSaved() when that has worked. Any thread may read it.
struct SaveSnapshot {
    Document document;
    StateId state;
};

// One change of the document: a transaction, an undo or a redo.
struct Change {
    Document before, after;
    Mapping mapping; // from positions in `before` to positions in `after`
};

// Keeps one observer registered and owns its callback: destroying it unsubscribes, also from inside a
// callback. It may outlive the Editor.
class Subscription {
public:
    Subscription() = default;
    Subscription(Subscription&&) noexcept = default;
    Subscription& operator=(Subscription&&) noexcept = default;
    Subscription(const Subscription&) = delete;
    Subscription& operator=(const Subscription&) = delete;
    ~Subscription() = default;

private:
    friend class Editor;
    using Callback = std::function<void(const Change&)>;
    explicit Subscription(std::shared_ptr<const Callback> callback) : callback_(std::move(callback)) {}

    std::shared_ptr<const Callback> callback_;
};

// Hands out the IDs of new things: blocks, stories, anchors, comments, field pairs, moves and lists. Each ID
// is handed out once, also when the transaction that was to use it fails or is undone. After the largest
// value next() would wrap to 0, so an importer must bound or renumber the IDs that it takes from a file.
class IdSource {
public:
    template <class NewId> NewId next() {
        NewId& last = std::get<NewId>(last_);
        ++last.value;
        return last;
    }
    // Never hand out this ID or a lower one of its kind.
    template <class NewId> void skip(NewId used) {
        NewId& last = std::get<NewId>(last_);
        if (last < used)
            last = used;
    }

private:
    std::tuple<BlockId, StoryId, AnchorId, CommentId, PairId, MoveId, NumId, AbstractNumId> last_;
};

// Injected so that tests are deterministic. It measures pauses in typing.
using Clock = std::function<std::chrono::steady_clock::time_point()>;

// The time that tracked changes get, injected as well.
using WallClock = std::function<std::chrono::system_clock::time_point()>;

// What a command reads to build a transaction (SPEC 5.6). Refers to the Editor, so use it before the next
// change. Only `ids` can be changed through it, and that is not part of the document.
struct EditContext {
    const Document& document;
    const Selection& selection;
    bool tracking;
    const std::u16string& author;
    const Clock& clock;
    IdSource& ids;
    // Formatting chosen with no selection, for the next typed text (SPEC 5.5); all of its direct properties.
    // Null: none chosen, so new text looks like its surroundings.
    const Ref<RunProps>& typingProps;
    const WallClock& wallClock;
};

// Owns one open document, its selection and its undo history, and is the only thing that changes them
// (SPEC 5.1). For one thread; copies of document() may be read on any. No exception of the Editor's own
// work leaves a function that returns a Result or a bool, and on any failure, running out of memory
// included, nothing has changed. The constructor, onChange() and setAuthor() can throw std::bad_alloc.
class Editor {
public:
    // The document must be valid. It counts as saved.
    explicit Editor(
        Document initial, Clock clock = [] { return std::chrono::steady_clock::now(); },
        WallClock wallClock = [] { return std::chrono::system_clock::now(); });
    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;
    Editor(Editor&&) = delete;
    Editor& operator=(Editor&&) = delete;
    ~Editor() { assert(!isNotifying_); } // an observer must not destroy it: it is still in use

    const Document& document() const { return document_; } // copy it to take a snapshot
    // Always valid: its ends are in paragraphs of one story, within their text and not inside a surrogate
    // pair.
    const Selection& selection() const { return selection_; }
    // Fails for an invalid one. Not part of the history, and observers are not told.
    Result<void> setSelection(Selection selection);

    // Applies all steps, checks the result (SPEC 4.3) and makes it the document, as one undo step. Without
    // steps it only sets selectionAfter and typingProps, if given. Refused while observers are being told.
    Result<void> run(const Transaction& transaction);
    // False if there is nothing to undo or redo, on failure, and while observers are being told.
    bool undo();
    bool redo();
    // Of the document as it is: another one after each change, the old one again after its undo and redo.
    StateId state() const { return state_; }
    std::optional<UndoLabel> undoLabel() const; // empty: nothing to undo
    std::optional<UndoLabel> redoLabel() const;

    // Ends the current typing step, and what a transaction can join, so that the saved version stays
    // reachable by undo.
    SaveSnapshot takeSaveSnapshot();
    void markSaved(StateId state) { saved_ = state; }
    bool isModified() const { return state_ != saved_; }

    // The callback runs after every run(), undo() and redo() that changed the document, when the Editor is
    // up to date. It must not destroy the Editor. What it throws is swallowed: the change stays and the
    // other observers are still told. One registered inside a callback hears of the next change.
    [[nodiscard]] Subscription onChange(std::function<void(const Change&)> callback);

    // Settings, not part of the history.
    bool tracking() const { return tracking_; }
    void setTracking(bool on) { tracking_ = on; }
    const std::u16string& author() const { return author_; }
    void setAuthor(std::u16string_view author); // made legal text (SPEC 4.1)

    EditContext context() {
        return {document_, selection_, tracking_, author_, clock_, ids_, typingProps_, wallClock_};
    }

private:
    struct Entry {
        std::vector<Applied> applied;
        Selection before, after; // for undo and redo
        StateId stateBefore, stateAfter;
        UndoLabel label = UndoLabel::Edit;
    };
    // Where the last typing ended. Set only while the next keystroke may join the last entry.
    struct Keystroke {
        BlockId block;
        std::uint32_t end = 0;
        Run attributes;
        bool endsInSpace = false;
        std::chrono::steady_clock::time_point at;
    };

    static std::optional<Keystroke> keystrokeOf(const std::vector<Step>& steps,
                                                std::chrono::steady_clock::time_point at);
    bool continuesTyping(const std::vector<Step>& steps, std::chrono::steady_clock::time_point now) const;
    bool travel(bool isUndo); // one entry from one of the two lists to the other
    void notify(const Change& change);

    Document document_;
    Clock clock_;
    WallClock wallClock_;
    Selection selection_;
    Ref<RunProps> typingProps_;        // dropped by a new selection, undo and redo; not in the history
    std::vector<Entry> done_, undone_; // the last one is next
    std::optional<Keystroke> lastKeystroke_;
    StateId state_{1}, lastState_{1}, saved_{1};
    StateId snapshot_{}; // the last one that was taken to be saved
    IdSource ids_;
    bool tracking_ = false;
    std::u16string author_;
    std::vector<std::weak_ptr<const Subscription::Callback>> observers_;
    bool isNotifying_ = false;
};

// The document after the transaction, checked as by Editor::run(). For previews: no history, no editor.
Result<Document> applyToCopy(const Document& document, const Transaction& transaction);

} // namespace de

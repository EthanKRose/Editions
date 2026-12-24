#include "app/find_bar.h"

#include "app/document_session.h"
#include "app/found_text.h"
#include "app/page_canvas.h"
#include "app/selection_ends.h"
#include "core/commands/slice.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace de {

namespace {

constexpr std::uint32_t longestTaken = 200; // of a selection; more is no text to search for

QString counted(std::size_t count) {
    return count == 1 ? FindBar::tr("1 match") : FindBar::tr("%1 matches").arg(count);
}

} // namespace

FindBar::FindBar(DocumentSession& session, PageCanvas& canvas, QWidget* parent)
    : QWidget(parent), session_(session), canvas_(canvas), find_(new QLineEdit), with_(new QLineEdit),
      replacing_(new QWidget), matchCase_(new QCheckBox(tr("Match case"))),
      wholeWords_(new QCheckBox(tr("Whole words"))), previous_(new QPushButton(tr("Previous"))),
      next_(new QPushButton(tr("Next"))), replace_(new QPushButton(tr("Replace"))),
      replaceAll_(new QPushButton(tr("Replace All"))), status_(new QLabel), note_(new QLabel), job_(this) {
    setAccessibleName(tr("Find and replace"));
    find_->setAccessibleName(tr("Find"));
    with_->setAccessibleName(tr("Replace with"));
    status_->setObjectName(QStringLiteral("status"));
    note_->setObjectName(QStringLiteral("note"));
    note_->setWordWrap(true);
    for (QLineEdit* each : {find_, with_})
        each->setMinimumWidth(110);
    auto* close = new QPushButton(tr("Close"));

    auto* options = new QHBoxLayout;
    for (QWidget* each : std::initializer_list<QWidget*>{previous_, next_, matchCase_, wholeWords_})
        options->addWidget(each);
    options->addStretch(1);
    options->addWidget(close);
    auto* replacing = new QHBoxLayout(replacing_);
    replacing->setContentsMargins({});
    replacing->addWidget(replace_);
    replacing->addWidget(replaceAll_);
    replacing->addStretch(1);
    auto* withLabel = new QLabel(tr("Replace with:"));
    auto* rows = new QGridLayout(this);
    rows->setContentsMargins(8, 6, 8, 6);
    rows->addWidget(new QLabel(tr("Find:")), 0, 0);
    rows->addWidget(find_, 0, 1);
    rows->addLayout(options, 0, 2);
    rows->addWidget(withLabel, 1, 0);
    rows->addWidget(with_, 1, 1);
    rows->addWidget(replacing_, 1, 2);
    auto* state = new QHBoxLayout;
    state->addWidget(status_);
    state->addWidget(note_, 1);
    rows->addLayout(state, 2, 1, 1, 2);
    rows->setColumnStretch(1, 1);
    rows->setColumnStretch(2, 2);
    replacingLabel_ = withLabel;

    connect(find_, &QLineEdit::textChanged, this, &FindBar::search);
    connect(matchCase_, &QCheckBox::toggled, this, &FindBar::search);
    connect(wholeWords_, &QCheckBox::toggled, this, &FindBar::search);
    connect(previous_, &QPushButton::clicked, this, [this] { go(FindDirection::Backward); });
    connect(next_, &QPushButton::clicked, this, [this] { go(FindDirection::Forward); });
    connect(replace_, &QPushButton::clicked, this, &FindBar::replaceOne);
    connect(replaceAll_, &QPushButton::clicked, this, &FindBar::replaceAllMatches);
    connect(close, &QPushButton::clicked, this, &FindBar::dismiss);
    connect(&canvas_, &PageCanvas::viewChanged, this, &FindBar::showState);
    patience_.setSingleShot(true);
    patience_.setInterval(std::chrono::milliseconds{300});
    connect(&patience_, &QTimer::timeout, this, [this] { status_->setText(tr("Searching…")); });
    changes_ = session_.editor().onChange([this](const Change&) { search(); });
    hide();
}

FindBar::~FindBar() = default;

TextQuery FindBar::query() const {
    return {find_->text().toStdU16String(), matchCase_->isChecked(), wholeWords_->isChecked()};
}

void FindBar::open(bool withReplace) {
    canvas_.endComposition();
    const bool wasHidden = isHidden();
    replacingLabel_->setVisible(withReplace);
    with_->setVisible(withReplace);
    replacing_->setVisible(withReplace);
    show();
    const Editor& editor = session_.editor();
    const Selection& selection = editor.selection();
    const auto [from, to] = std::minmax(selection.anchor.offset, selection.head.offset);
    if (selection.anchor.block == selection.head.block && from < to && to - from <= longestTaken &&
        !currentMatch()) {
        const std::u16string text = plainText(copySlice(editor.document(), selection));
        if (text.size() == to - from && text.find(u'\n') == std::u16string::npos) // no pictures and breaks
            find_->setText(QString::fromStdU16String(text));
    }
    if (wasHidden)
        search();
    find_->setFocus();
    find_->selectAll();
}

void FindBar::dismiss() {
    if (isHidden())
        return;
    hide();
    search(); // which forgets what was found
    canvas_.setFocus();
}

void FindBar::keyPressEvent(QKeyEvent* event) {
    const bool isEnter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
    if (event->key() == Qt::Key_Escape)
        dismiss();
    else if (isEnter && find_->hasFocus())
        go(event->modifiers().testFlag(Qt::ShiftModifier) ? FindDirection::Backward : FindDirection::Forward);
    else if (isEnter && with_->hasFocus())
        replaceOne();
    else if (auto* button = qobject_cast<QPushButton*>(focusWidget()); isEnter && button)
        button->click();
    else
        QWidget::keyPressEvent(event);
}

// ---- Searching ----

void FindBar::search() {
    ++searches_;
    wanted_.request_stop();
    wanted_ = {};
    isCurrent_ = false;
    unseen_.reset();
    pending_.reset();
    report_.clear();
    if (isHidden() || find_->text().isEmpty()) {
        patience_.stop();
        found_.reset();
        canvas_.setMatches(nullptr);
    } else {
        if (!patience_.isActive())
            patience_.start();
        startSearch();
    }
    showState();
}

void FindBar::startSearch() {
    if (job_.isRunning()) // then the next one starts when it is done
        return;
    struct Task {
        Document document;
        TextQuery query;
        std::shared_ptr<const FoundText> found = {};
    };
    const auto task = std::make_shared<Task>(Task{session_.editor().document(), query()});
    job_.start(
        [task, wanted = wanted_.get_token()](const std::stop_token& stop) {
            task->found = std::make_shared<const FoundText>(task->document, task->query, [&] {
                return !stop.stop_requested() && !wanted.stop_requested();
            });
        },
        [this, task, asked = searches_] {
            if (asked == searches_)
                takeResult(task->found);
            else if (!isHidden() && !find_->text().isEmpty())
                startSearch();
        });
}

void FindBar::takeResult(std::shared_ptr<const FoundText> found) {
    patience_.stop();
    found_ = std::move(found);
    canvas_.setMatches(found_);
    isCurrent_ = true;
    if (const auto direction = std::exchange(pending_, std::nullopt))
        go(*direction);
    showState();
}

std::optional<std::size_t> FindBar::currentMatch() const {
    if (!isCurrent_ || !found_)
        return std::nullopt;
    const Selection& selection = session_.editor().selection();
    if (unseen_ && unseen_->selection == selection)
        return unseen_->index;
    return found_->indexOf(selection);
}

void FindBar::go(FindDirection direction) {
    if (find_->text().isEmpty()) {
        open(!with_->isHidden());
        return;
    }
    canvas_.endComposition();
    if (isHidden()) {
        show();
        search();
    }
    report_.clear();
    if (!isCurrent_) {
        pending_ = direction;
        return;
    }
    if (found_ && !found_->all.empty()) {
        const Editor& editor = session_.editor();
        const bool isForward = direction == FindDirection::Forward;
        Position from;
        if (const std::optional<std::size_t> current = currentMatch()) {
            from = isForward ? found_->all[*current].to : found_->all[*current].from;
        } else {
            const auto [start, end] = endsOf(
                *leavesAround(session_.layout().state(), editor.selection().head.block), editor.selection());
            from = isForward ? end : start;
        }
        if (const std::optional<TextMatch> match =
                findText(editor.document(), found_->all, from, direction)) {
            unseen_.reset();
            if (found_->isInNote(*match) || !canvas_.selectMatch(*match))
                unseen_ = Unseen{found_->indexOf({match->from, match->to}).value_or(0), editor.selection()};
        }
    }
    showState();
}

// ---- Replacing ----

void FindBar::replaceOne() {
    canvas_.endComposition();
    const std::optional<std::size_t> current = currentMatch();
    if (current && !unseen_ && found_->all[*current].isReplaceable) {
        const std::u16string text = with_->text().toStdU16String();
        if (!canvas_.run([&](const EditContext& context) { return replaceMatch(context, query(), text); },
                         Affinity::Before))
            return;
    }
    go(FindDirection::Forward);
}

void FindBar::replaceAllMatches() {
    canvas_.endComposition();
    const Editor& editor = session_.editor();
    const Ref<StoryMap> before = editor.document().stories;
    std::size_t replaced = 0, left = 0;
    const std::u16string text = with_->text().toStdU16String();
    const bool isDone = canvas_.run(
        [&](const EditContext& context) {
            const std::vector<TextMatch> all = findAll(context.document, query());
            replaced = static_cast<std::size_t>(std::ranges::count(all, true, &TextMatch::isReplaceable));
            left = all.size() - replaced;
            return replaceAll(context, query(), text);
        },
        canvas_.caret().affinity);
    if (!isDone)
        return;
    report_ = editor.document().stories == before ? tr("Nothing was replaced.")
                                                  : tr("Replaced %1.").arg(counted(replaced));
    if (left == 1)
        report_ += QChar(' ') + tr("1 match is in a field or contents list and was left.");
    else if (left > 1)
        report_ += QChar(' ') + tr("%1 matches are in fields or contents lists and were left.").arg(left);
    showState();
}

// ---- What the bar shows ----

void FindBar::showState() {
    if (isHidden())
        return;
    if (unseen_ && unseen_->selection != session_.editor().selection())
        unseen_.reset();
    const std::optional<std::size_t> current = currentMatch();
    const bool isEmpty = find_->text().isEmpty();
    if (isEmpty)
        status_->clear();
    else if (isCurrent_ && !found_)
        status_->setText(tr("The search failed."));
    else if (isCurrent_ && found_->all.empty())
        status_->setText(tr("No matches"));
    else if (current)
        status_->setText(tr("%1 of %2").arg(*current + 1).arg(found_->all.size()));
    else if (isCurrent_)
        status_->setText(counted(found_->all.size()));

    const bool isFixed = current && !found_->all[*current].isReplaceable;
    QString note = report_;
    if (note.isEmpty() && current && unseen_)
        note = found_->isInNote(found_->all[*current])
                   ? tr("This match is in a note, which cannot be shown yet.")
                   : tr("This match is in a part of a header or footer that no page shows.");
    else if (note.isEmpty() && isFixed)
        note = tr("This match is in a field or contents list, so it cannot be replaced.");
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
    for (QPushButton* each : {previous_, next_, replaceAll_})
        each->setEnabled(!isEmpty);
    replace_->setEnabled(!isEmpty && !isFixed);
}

} // namespace de

#include "core/edit/editor.h"

#include "core/model/validate.h"
#include "support/everything.h"
#include "support/random_steps.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace de;
using namespace de::test;
using namespace std::chrono_literals;

namespace {

using Time = std::chrono::steady_clock::time_point;

// One version of the document as the model remembers it.
struct Version {
    Document document = {};
    int number = 0;                     // of this state, never reused
    std::optional<StateId> id;          // the editor's name for it, once a snapshot told it
    Selection arrived = {};             // what redo restores
    Selection left = {};                // what undo restores: set when the next transaction runs
    std::vector<Mapping> mappings = {}; // of the steps that led here from the version before
};

// Where the last keystroke ended, if the next one may join it.
struct LastKey {
    Position end = {};
    bool bold = false;
    bool space = false;
    Time at = {};
};

std::optional<Paragraphs::mapped_type> paragraphAt(const Paragraphs& all, BlockId id) {
    const auto found = all.find(id);
    return found == all.end() ? std::nullopt : std::optional(found->second);
}

bool isPlace(const Paragraphs& all, Position position) {
    const auto node = paragraphAt(all, position.block);
    if (!node || position.offset > (*node)->text.size())
        return false;
    const std::u16string& text = (*node)->text;
    return position.offset == 0 || position.offset == text.size() || text[position.offset] < 0xDC00 ||
           text[position.offset] > 0xDFFF;
}

// SPEC 5.6 and the task: a place that is there, else the start of the body.
Position placed(const Document& document, Position position) {
    const Paragraphs all = paragraphsOf(document);
    if (const auto node = paragraphAt(all, position.block)) {
        const auto length = static_cast<std::uint32_t>((*node)->text.size());
        position.offset = std::min(position.offset, length);
        if (!isPlace(all, position))
            --position.offset;
        return position;
    }
    std::optional<BlockId> first;
    eachNode(body(document), [&first](const auto& node) {
        if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
            if (!first)
                first = node->id;
    });
    return {first.value_or(BlockId{}), 0};
}

std::optional<StoryId> storyOf(const Document& document, BlockId block) {
    for (const Ref<Story>& story : document.stories->all()) {
        bool isThere = false;
        eachNode(story->blocks, [&](const auto& node) { isThere = isThere || node->id == block; });
        if (isThere)
            return story->id;
    }
    return {};
}

bool inOneStory(const Document& document, const Selection& selection) {
    return storyOf(document, selection.anchor.block) == storyOf(document, selection.head.block);
}

bool sameMapping(const Mapping& a, const Mapping& b, const Document& from) {
    for (const auto& [id, node] : paragraphsOf(from))
        for (std::uint32_t offset = 0; offset <= node->text.size(); ++offset)
            for (const Gravity gravity : {Gravity::Before, Gravity::After})
                if (!(a.map({id, offset}, gravity) == b.map({id, offset}, gravity)))
                    return false;
    return true;
}

bool isValid([[maybe_unused]] const Document& before, const Document& after) {
#ifdef NDEBUG
    return validateTouched(before, after).empty();
#else
    return validate(after).empty();
#endif
}

struct Counts {
    int ran = 0, refused = 0, merged = 0, undone = 0, redone = 0, savedAndClean = 0;
};

// An editor and the simple model of it, driven by one seed.
class Scenario {
public:
    explicit Scenario(std::uint32_t seed, Counts& counts)
        : random_(seed), counts_(counts), editor_(everything(), [time = now_] { return *time; }),
          watch_(editor_.onChange([this](const Change& change) { seen_.push_back(change); })) {
        versions_.push_back({editor_.document(), 0, {}, editor_.selection(), editor_.selection(), {}});
        snapshot();
        savedId_ = versions_.front().id.value_or(StateId{});
    }

    void act() {
        *now_ += pick(8) == 0 ? 2s : std::chrono::milliseconds(pick(300));
        seen_.clear();
        switch (pick(12)) {
        case 0:
        case 1:
            travel(true);
            break;
        case 2:
            travel(false);
            break;
        case 3:
            snapshot();
            break;
        case 4:
            markSaved();
            break;
        case 5:
            select();
            break;
        case 6:
            transaction(true);
            break;
        case 7:
        case 8:
        case 9:
            for (std::size_t more = pick(4); more > 0; --more) { // typing comes in runs
                key();
                check();
                seen_.clear();
                *now_ += std::chrono::milliseconds(pick(300));
            }
            key();
            break;
        default:
            transaction(false);
            break;
        }
        check();
    }

    void unwind() {
        while (at_ > 0) {
            seen_.clear();
            travel(true);
            check();
        }
        seen_.clear();
        travel(true); // nothing left
        check();
        while (at_ + 1 < versions_.size()) {
            seen_.clear();
            travel(false);
            check();
        }
        seen_.clear();
        travel(false);
        check();
    }

private:
    std::size_t pick(std::size_t count) { return static_cast<std::size_t>(random_() % count); }

    void check() {
        const Version& now = versions_[at_];
        REQUIRE(editor_.document() == now.document);
        REQUIRE(editor_.selection() == selection_);
        const Paragraphs all = paragraphsOf(editor_.document());
        REQUIRE(isPlace(all, selection_.anchor));
        REQUIRE(isPlace(all, selection_.head));
        REQUIRE(inOneStory(editor_.document(), selection_));
        REQUIRE(editor_.isModified() == (now.number != saved_));
        REQUIRE(editor_.undoLabel().has_value() == (at_ > 0));
        REQUIRE(editor_.redoLabel().has_value() == (at_ + 1 < versions_.size()));
        if (!editor_.isModified() && saved_ != 0)
            ++counts_.savedAndClean;
    }

    void checkChange(const Document& before, const Mapping& expected) {
        REQUIRE(seen_.size() == 1);
        REQUIRE(seen_[0].before == before);
        REQUIRE(seen_[0].after == editor_.document());
        REQUIRE(sameMapping(seen_[0].mapping, expected, before));
        REQUIRE(sameMapping(seen_[0].mapping.inverted(), expected.inverted(), editor_.document()));
    }

    void travel(bool isUndo) {
        const bool can = isUndo ? at_ > 0 : at_ + 1 < versions_.size();
        const Document before = editor_.document();
        REQUIRE((isUndo ? editor_.undo() : editor_.redo()) == can);
        if (!can) {
            REQUIRE(seen_.empty());
            return;
        }
        Mapping expected;
        if (isUndo) {
            const std::vector<Mapping>& steps = versions_[at_].mappings;
            for (auto it = steps.rbegin(); it != steps.rend(); ++it)
                expected.append(it->inverted());
            --at_;
            selection_ = versions_[at_].left;
            ++counts_.undone;
        } else {
            ++at_;
            for (const Mapping& step : versions_[at_].mappings)
                expected.append(step);
            selection_ = versions_[at_].arrived;
            ++counts_.redone;
        }
        last_.reset();
        checkChange(before, expected);
        // The editor's name for this version still names it.
        if (const std::optional<StateId> id = versions_[at_].id) {
            editor_.markSaved(*id);
            REQUIRE_FALSE(editor_.isModified());
            editor_.markSaved(savedId_);
        }
    }

    void snapshot() {
        const SaveSnapshot taken = editor_.takeSaveSnapshot();
        Version& now = versions_[at_];
        REQUIRE(taken.document == now.document);
        if (now.id) {
            REQUIRE(taken.state == *now.id);
        } else {
            for (const auto& [id, number] : snapshots_)
                REQUIRE(id != taken.state); // never reused
            now.id = taken.state;
            snapshots_.emplace_back(taken.state, now.number);
        }
        last_.reset();
    }

    void markSaved() {
        if (snapshots_.empty())
            return;
        const auto [id, number] = snapshots_[pick(2) == 0 ? snapshots_.size() - 1 : pick(snapshots_.size())];
        editor_.markSaved(id);
        saved_ = number;
        savedId_ = id;
    }

    Position somewhere() {
        const Paragraphs all = paragraphsOf(editor_.document());
        const auto chosen = std::next(all.begin(), signedOf(pick(all.size())));
        const auto length = static_cast<std::uint32_t>(chosen->second->text.size());
        Position result{chosen->first, static_cast<std::uint32_t>(pick(length + 1))};
        if (!isPlace(all, result))
            --result.offset;
        return result;
    }

    void select() {
        if (pick(2) == 0) { // away and back
            const Selection here = selection_;
            choose();
            REQUIRE(editor_.setSelection(here).ok());
            selection_ = here;
        } else {
            choose();
        }
    }

    void choose() {
        const Position head = somewhere();
        const Selection chosen{pick(2) == 0 ? head : somewhere(), head};
        const bool isAllowed = inOneStory(editor_.document(), chosen);
        REQUIRE(editor_.setSelection(chosen).ok() == isAllowed);
        if (!isAllowed)
            return;
        if (chosen != selection_)
            last_.reset();
        selection_ = chosen;
    }

    // Runs the transaction on both sides. `merges`: it continues the typing before it.
    bool run(const Transaction& transaction, bool merges) {
        const Document before = editor_.document();
        Document expected = before;
        std::vector<Mapping> mappings;
        Mapping whole;
        bool works = true;
        for (const Step& step : transaction.steps) {
            const Result<Applied> applied = applyStep(expected, step);
            if (!applied) {
                works = false;
                break;
            }
            mappings.push_back(applied.value().mapping);
            whole.append(applied.value().mapping);
        }
        works = works && isValid(before, expected);
        Selection after = selection_;
        if (works) {
            if (transaction.selectionAfter) {
                after = *transaction.selectionAfter;
                const Paragraphs all = paragraphsOf(expected);
                works = isPlace(all, after.anchor) && isPlace(all, after.head) && inOneStory(expected, after);
            } else {
                after = {placed(expected, whole.map(after.anchor, Gravity::After).pos),
                         placed(expected, whole.map(after.head, Gravity::After).pos)};
                if (!inOneStory(expected, after))
                    after.anchor = after.head;
            }
        }
        REQUIRE(editor_.run(transaction).ok() == works);
        if (!works) {
            REQUIRE(seen_.empty());
            ++counts_.refused;
            return false;
        }
        ++counts_.ran;
        if (merges) {
            ++counts_.merged;
            Version& top = versions_[at_];
            top.document = std::move(expected);
            top.number = ++numbers_;
            top.id.reset();
            top.arrived = after;
            top.mappings.insert(top.mappings.end(), mappings.begin(), mappings.end());
        } else {
            versions_[at_].left = selection_;
            versions_.resize(at_ + 1);
            versions_.push_back({std::move(expected), ++numbers_, {}, after, after, mappings});
            ++at_;
        }
        selection_ = after;
        last_.reset();
        checkChange(before, whole);
        return true;
    }

    // One to four random steps. With `spoiled`, one more that fails, or a selection that does not exist.
    void transaction(bool spoiled) {
        Transaction result;
        Document scratch = editor_.document();
        RandomSteps steps(static_cast<std::uint32_t>(random_()), scratch);
        for (std::size_t count = 1 + pick(4); count > 0; --count) {
            result.steps.push_back(steps.next(scratch));
            REQUIRE(applyStep(scratch, result.steps.back()).ok());
        }
        if (spoiled) {
            if (pick(2) == 0)
                result.steps.push_back(ReplaceText{{999999}, 0, 0, {}});
            else
                result.selectionAfter = Selection{{{999999}, 0}, {{999999}, 0}};
        } else if (pick(4) == 0) {
            const Paragraphs all = paragraphsOf(scratch);
            result.selectionAfter = Selection{{all.begin()->first, 0}, {std::prev(all.end())->first, 0}};
        }
        const bool ran = run(result, false);
        REQUIRE_FALSE((spoiled && ran));
    }

    // A keystroke at the head of the selection, or sometimes elsewhere.
    void key() {
        const Position at = pick(8) == 0 ? somewhere() : selection_.head;
        const bool isSpace = pick(4) == 0;
        const bool isBold = pick(8) == 0;
        const Piece piece = r(isSpace ? u" " : u"k", isBold ? bold() : RunProps{});
        const bool merges = last_ && last_->end == at && last_->bold == isBold && *now_ - last_->at < 1s &&
                            (!last_->space || isSpace);
        const Transaction typed{{ReplaceText{at.block, at.offset, at.offset, slice({piece})}},
                                {},
                                UndoLabel::Typing,
                                CoalesceKey::Typing};
        if (run(typed, merges))
            last_ = LastKey{{at.block, at.offset + 1}, isBold, isSpace, *now_};
    }

    std::mt19937 random_;
    Counts& counts_;
    std::shared_ptr<Time> now_ = std::make_shared<Time>();
    Editor editor_;
    std::vector<Change> seen_;
    Subscription watch_;

    std::vector<Version> versions_;
    std::size_t at_ = 0;
    Selection selection_ = editor_.selection();
    std::optional<LastKey> last_;
    std::vector<std::pair<StateId, int>> snapshots_;
    int numbers_ = 0, saved_ = 0;
    StateId savedId_;
};

} // namespace

TEST_CASE("an editor behaves like a list of document versions through any mix of actions") {
    constexpr std::uint32_t firstSeed = 20261223;
    REQUIRE(validate(everything()).empty());
    Counts counts;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 12; ++seed) {
        INFO("seed " << seed);
        Scenario run(seed, counts);
        for (int i = 0; i < 80; ++i) {
            INFO("action " << i);
            run.act();
        }
        run.unwind();
    }
    // The generator does reach what it is meant to reach.
    CHECK(counts.ran >= 200);
    CHECK(counts.refused >= 50);
    CHECK(counts.merged >= 30);
    CHECK(counts.undone >= 100);
    CHECK(counts.redone >= 50);
    CHECK(counts.savedAndClean >= 10);
}

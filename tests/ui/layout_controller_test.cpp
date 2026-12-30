#include "app/layout_controller.h"

#include "layout/geometry.h"
#include "layout/page_builder.h"
#include "support/fake_shaper.h"
#include "support/page_numbers.h"
#include "support/pages.h"
#include "support/tables.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QObject>

#include <catch2/catch_message.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <semaphore>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

// The worker stops where a test wants it, because its shaper waits at a gate. The clock moves a millisecond
// each time it is read. So nothing here depends on how fast the machine is.

using namespace de;
using namespace de::test;

int main(int argc, char** argv) {
    const QCoreApplication app(argc, argv); // for the events
    return Catch::Session().run(argc, argv);
}

namespace {

class Gate {
public:
    explicit Gate(bool isOpen) : isOpen_(isOpen) {}

    // For the worker, before it shapes something.
    void pass() {
        std::unique_lock lock(mutex_);
        ++passed;
        if (isOpen_)
            return;
        isWaiting_ = true;
        changed_.notify_all();
        changed_.wait(lock, [this] { return isOpen_ || permits_ > 0; });
        isWaiting_ = false;
        permits_ -= isOpen_ ? 0 : 1;
    }

    bool isWaiting() {
        const std::scoped_lock lock(mutex_);
        return isWaiting_ && permits_ == 0;
    }
    void open() {
        const std::scoped_lock lock(mutex_);
        isOpen_ = true;
        changed_.notify_all();
    }
    void letOnePass() {
        const std::scoped_lock lock(mutex_);
        ++permits_;
        changed_.notify_all();
    }

    std::atomic<std::size_t> passed = 0;
    std::size_t shapedAtOnce = 0;                     // by the thread of the user interface
    std::atomic<bool> fails = false, isMixed = false; // whether a shaper was used on another thread
    bool failsAtOnce = false;                         // on the thread of the user interface

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    bool isOpen_, isWaiting_ = false;
    int permits_ = 0;
};

class GatedShaper final : public TextShaper {
public:
    GatedShaper(Gate& gate, std::thread::id main)
        : gate_(gate), isWorker_(std::this_thread::get_id() != main) {}

    Ref<ShapedText> shape(std::u16string_view text, std::span<const StyledSpan> spans,
                          Direction base) override {
        if (std::this_thread::get_id() != own_)
            gate_.isMixed = true;
        if (isWorker_)
            gate_.pass();
        else
            ++gate_.shapedAtOnce;
        if (isWorker_ && gate_.fails)
            throw std::runtime_error("no shape");
        if (!isWorker_ && gate_.failsAtOnce)
            throw std::runtime_error("no shape at once");
        return shaper_.shape(text, spans, base);
    }
    std::span<const Cluster> clusters(const ShapedText& text) const override {
        return shaper_.clusters(text);
    }
    LineGlyphs line(const ShapedText& text, std::uint32_t begin, std::uint32_t end) override {
        return shaper_.line(text, begin, end);
    }
    FontMetrics metrics(const FontRequest& font) override { return shaper_.metrics(font); }

private:
    FakeShaper shaper_;
    Gate& gate_;
    std::thread::id own_ = std::this_thread::get_id();
    bool isWorker_;
};

LayoutState fullLayout(const Document& document) {
    FakeShaper shaper;
    return layoutAll(document, computeDerivedData(document), shaper);
}

// A document in a controller. Each signal checks that all pages are of the newest version.
struct Session {
    Gate gate;
    int millisecondsPerLook = 1;
    bool hasNumbers = false; // of pages: then the pages are not those of a single pass
    std::chrono::steady_clock::time_point now;
    std::unique_ptr<LayoutController> controller;
    LayoutState full; // of the newest version
    std::vector<std::pair<std::size_t, std::size_t>> signaled;
    std::vector<Ref<PageLayout>> shown;
    int failures = 0;

    explicit Session(const Document& document, bool isOpen = false,
                     std::chrono::milliseconds delay = std::chrono::milliseconds{0}, std::size_t visible = 1,
                     bool numbers = false)
        : gate(isOpen), hasNumbers(numbers), full(fullLayout(document)) {
        LayoutTools tools;
        tools.makeShaper = [this, main = std::this_thread::get_id()] {
            return std::make_unique<GatedShaper>(gate, main);
        };
        tools.clock = [this] { return now += std::chrono::milliseconds{millisecondsPerLook}; };
        tools.workerDelay = delay;
        controller = std::make_unique<LayoutController>(nullptr, tools);
        QObject::connect(controller.get(), &LayoutController::layoutChanged, controller.get(),
                         [this](std::size_t first, std::size_t last) { check(first, last); });
        QObject::connect(controller.get(), &LayoutController::layoutFailed, controller.get(),
                         [this] { ++failures; });
        controller->setVisibleEnd(visible);
        controller->setDocument(document);
    }
    ~Session() { gate.open(); } // before the controller waits for the worker
    Session(const Session&) = delete;
    Session(Session&&) = delete;
    Session& operator=(const Session&) = delete;
    Session& operator=(Session&&) = delete;

    const LayoutState& state() const { return controller->state(); }

    void change(const Document& document) {
        full = fullLayout(document);
        controller->documentChanged({state().document, document, {}});
    }

    void check(std::size_t first, std::size_t last) {
        signaled.emplace_back(first, last);
        const std::vector<Ref<PageLayout>>& pages = state().pages;
        if (!hasNumbers) {
            REQUIRE(pages.size() <= full.pages.size());
            CHECK(std::ranges::equal(pages, std::span(full.pages).first(pages.size()), isEqual<PageLayout>));
            CHECK(state().isComplete() == (pages.size() == full.pages.size()));
        }
        // The range says what is new on the screen.
        const auto next = controller->pages();
        CHECK(std::ranges::equal(pages, next.first(pages.size())));
        CHECK((!state().isComplete() || next.size() == pages.size()));
        for (std::size_t i = 0; i < std::max(shown.size(), next.size()); ++i)
            if (i < first || i >= last)
                CHECK((i < shown.size() && i < next.size() && shown[i] == next[i]));
        shown.assign(next.begin(), next.end());
    }

    template <class Condition> static void waitUntil(const Condition& condition) {
        while (!condition())
            QCoreApplication::processEvents(QEventLoop::AllEvents);
    }
    void waitForWorker() {
        waitUntil([this] { return gate.isWaiting(); });
    }
    // Lets the worker, which waits, end its job, without any event.
    void finishWork() {
        std::binary_semaphore isDone(0);
        const auto connection = QObject::connect(
            controller.get(), &LayoutController::workerFinished, controller.get(),
            [&isDone] { isDone.release(); }, Qt::DirectConnection);
        gate.open();
        isDone.acquire();
        QObject::disconnect(connection);
    }
    void finish() {
        gate.open();
        waitUntil([this] { return state().isComplete(); });
        CHECK_FALSE(gate.isMixed);
    }
};

// A document of this many pages: paragraphs of two lines each, numbered from 1.
Document longText(std::size_t count) {
    std::vector<Block> list;
    for (std::size_t i = 0; i < count * 5 / 2; ++i) {
        Paragraph each = rows(2);
        each.id = {i + 1};
        list.push_back(block(std::move(each)));
    }
    return withBody(pages(p()), BlockList(list));
}
Document withText(const Document& document, std::uint64_t block, const std::u16string& text) {
    return withBody(document, withParagraph(body(document), {block}, [&](Paragraph& each) {
                        const Paragraph other = p(text);
                        each.text = other.text;
                        each.runs = other.runs;
                    }));
}
Document withLargeText(Document document) {
    StyleSheet sheet = *document.styles;
    sheet.defaultRun = ref(only(&RunProps::size, pt(12)));
    document.styles = ref(sheet);
    return document;
}

} // namespace

TEST_CASE("layout: the first pages come at once and the rest from the worker") {
    Session session(longText(20), false, std::chrono::milliseconds{0}, 20);
    CHECK(session.state().pages.size() == 2); // 6 looks at the clock
    CHECK(session.signaled.size() == 1);
    session.finish();
    CHECK(session.signaled == std::vector<std::pair<std::size_t, std::size_t>>{{0, 2}, {2, 20}});
}

TEST_CASE("layout: a change that moves no page needs no worker") {
    Session session(longText(20), true);
    session.finish();
    const std::size_t before = session.gate.passed;
    session.change(withText(session.state().document, 30, u"xy\nx"));
    CHECK(session.state().isComplete());
    CHECK(session.signaled.back() == std::pair<std::size_t, std::size_t>{11, 12});
    session.change(session.state().document);
    CHECK(session.signaled.back().first == session.signaled.back().second);
    for (int i = 0; i < 100; ++i)
        QCoreApplication::processEvents();
    CHECK(session.gate.passed == before);
}

TEST_CASE("layout: visible pages, the budget and the changed page end the part that is done at once") {
    const Document document = longText(40);
    Session session(document, true);
    session.finish();
    // One more line moves all pages behind it.
    const Document moved = withText(document, 1, u"x\nx\nx");
    session.controller->setVisibleEnd(3);
    session.millisecondsPerLook = 0;
    session.change(moved);
    CHECK(session.state().pages.size() == 3); // the visible ones
    CHECK(session.controller->pages().size() == 40);
    session.finish();
    session.controller->setVisibleEnd(30);
    session.millisecondsPerLook = 1;
    session.change(document);
    CHECK(session.state().pages.size() == 2); // the budget
    session.finish();
}

TEST_CASE("layout: a change beyond the budget is laid out up to its page") {
    const Document document = longText(40);
    Session session(document, false, std::chrono::milliseconds{0}, 40); // nothing comes from the worker
    REQUIRE(session.state().pages.size() == 2);
    session.millisecondsPerLook = 100;
    const Document typed = withText(document, 76, u"xy\nx"); // on page 31
    session.change(typed);
    CHECK(session.state().pages.size() == 31);
    // The next one goes on from there, although there is no complete layout yet.
    session.change(withText(typed, 80, u"xy\nx"));
    CHECK(session.state().pages.size() == 32);
    CHECK(session.signaled.back().first == 31); // the pages before are the same objects

    // A paragraph over many pages is finished, however long it takes.
    Session large(pages(rows(1), rows(50), rows(20)));
    large.millisecondsPerLook = 100;
    large.change(withText(large.state().document, 2, std::u16string(1'000, u'x')));
    CHECK(large.state().pages.size() == 11);
    large.finish();
}

TEST_CASE("layout: a key that changes the columns of a table shows its own row at once") {
    // All rows change, but the caret is in the one that is typed in.
    Table table;
    for (int i = 0; i < 100; ++i)
        table.rows.push_back(ref(row(cell(p(u"a")), cell(p(u"b")))));
    table.grid.assign(2, pt(50));
    const Document document = pages(table, p());
    const BlockId typed =
        std::get<Ref<Paragraph>>(get<Table>(body(document), 0).rows[80]->cells[0]->children.at(0))->id;
    Session session(document, true);
    session.finish();
    const auto widthOf = [&session] { return session.state().pages[0]->cells[0].rect.width; };
    const Emu before = widthOf();
    session.millisecondsPerLook = 100;
    const std::size_t signaled = session.signaled.size();
    session.change(withText(document, typed.value, u"aaaaaa"));
    CHECK(widthOf() != before);
    CHECK(session.state().pages.size() == 17); // five rows on each
    CHECK(session.signaled.size() == signaled + 1);
    session.finish();
}

TEST_CASE("layout: a key in a merged cell shows its place at once, also below the visible pages") {
    // Nine lines of text beside ten rows, then a cell over twenty; five lines are on a page.
    const auto merged = [](VerticalMerge merge, Cell cell) {
        return with(only(&CellProps::verticalMerge, merge), std::move(cell));
    };
    Table table = fixedTable({50, 50});
    for (int i = 0; i < 30; ++i)
        table.rows.push_back(
            ref(row(i == 0 || i == 10 ? merged(VerticalMerge::Start, cell(rows(i == 0 ? 9 : 1)))
                                      : merged(VerticalMerge::Continue, cell(p())),
                    cell(p(u"b")))));
    const Document document = pages(table, p());
    const Table& shown = get<Table>(body(document), 0);
    const auto typeAt = [&](std::size_t row, std::size_t column, std::size_t page) {
        const BlockId id = std::get<Ref<Paragraph>>(shown.rows[row]->cells[column]->children.at(0))->id;
        const std::u16string before = paragraphsOf(document).at(id)->text;
        Session session(document, true);
        session.finish();
        session.change(withText(document, id.value, before + u"y"));
        const Position end{id, static_cast<std::uint32_t>(before.size() + 1)};
        session.controller->ensureLaidOut(end);
        const std::optional<PageRect> place = Geometry(session.state()).caretRect({end, Affinity::Before});
        REQUIRE(place);
        CHECK(place->page == page);
        // The rest of the merged rows is left, unless the pages from the last layout serve again.
        CHECK((session.state().isComplete() ? row == 0 : session.state().pages.size() == page + 1));
    };
    typeAt(0, 0, 1);
    typeAt(1, 1, 0);
    typeAt(10, 0, 2);
    typeAt(11, 1, 2);
}

TEST_CASE("layout: what the worker has laid out costs no shaping at once") {
    const Document document = longText(40);
    Session session(document, true);
    session.finish();
    const std::size_t before = session.gate.shapedAtOnce;
    const Document first = withText(document, 1, u"x\nx\nx"); // moves all pages
    session.change(first);
    REQUIRE_FALSE(session.state().isComplete());
    session.change(withText(first, 98, u"xy\nx")); // the pages between are filled again
    CHECK(session.state().pages.size() >= 39);
    CHECK(session.gate.shapedAtOnce - before <= 5); // the lines of the two paragraphs
    session.finish();
}

TEST_CASE("layout: a second change before the worker is done, in another place") {
    const Document document = longText(40);
    Session session(document, true);
    session.finish();
    const Document first = withText(document, 10, u"x\nx\nx");
    session.change(first);
    REQUIRE_FALSE(session.state().isComplete());
    session.change(withText(first, 90, u"xy\nx"));
    const std::size_t atOnce = session.state().pages.size();
    CHECK(atOnce >= 36);
    session.finish();
    CHECK(session.signaled.back().first >= atOnce); // what was done at once stays as it is
}

TEST_CASE("layout: a change during a job drops its result") {
    Session session(longText(20));
    session.waitForWorker();
    session.change(withText(session.state().document, 3, u"x\nx\nx"));
    const std::size_t heard = session.signaled.size();
    session.finish();
    CHECK(session.signaled.size() == heard + 1); // one result, and each signal checks the pages

    // The result is there already, but the change comes first.
    Session late(longText(20));
    late.waitForWorker();
    late.finishWork();
    REQUIRE_FALSE(late.state().isComplete());
    late.change(withText(late.state().document, 3, u"x\nx\nx"));
    const std::size_t before = late.signaled.size();
    late.finish();
    CHECK(late.signaled.size() == before + 1);
}

TEST_CASE("layout: the worker waits for a pause") {
    CHECK(LayoutTools().workerDelay == std::chrono::milliseconds{50});
    Session session(longText(20), true, std::chrono::hours{1});
    for (int i = 0; i < 100; ++i)
        QCoreApplication::processEvents();
    CHECK(session.gate.passed == 0);
    CHECK_FALSE(session.state().isComplete());
}

TEST_CASE("layout: up to a position at once") {
    const Document document = longText(40);
    Session session(document);
    session.waitForWorker();
    session.controller->ensureLaidOut({{60}, 1});
    CHECK(session.state().pages.size() == 24);
    const std::size_t heard = session.signaled.size();
    session.controller->ensureLaidOut({{50}, 1}); // is there
    session.controller->ensureLaidOut({{999}, 0});
    CHECK(session.signaled.size() == heard);
    session.controller->ensureLaidOut({{100}, 1});
    CHECK(session.state().isComplete());
    CHECK(session.signaled.size() == heard + 1);
    // The worker has nothing to do any more.
    session.gate.open();
    for (int i = 0; i < 100; ++i)
        QCoreApplication::processEvents();
    CHECK(session.signaled.size() == heard + 1);
}

TEST_CASE("layout: up to a page at once") {
    Session session(longText(40));
    session.waitForWorker();
    session.controller->ensurePage(23);
    CHECK(session.state().pages.size() == 24);
    const std::size_t heard = session.signaled.size();
    session.controller->ensurePage(23); // is there
    CHECK(session.signaled.size() == heard);
    session.controller->ensurePage(999);
    CHECK(session.state().isComplete());
    session.controller->ensurePage(999);
    CHECK(session.signaled.size() == heard + 1);
}

TEST_CASE("layout: a failure at once is told, and does not stop the worker for good") {
    Session session(longText(20));
    session.waitForWorker();
    const Document old = session.state().document;
    const Document next = withText(old, 1, u"new");
    session.gate.failsAtOnce = true;
    CHECK_NOTHROW(session.controller->documentChanged({old, next, {}}));
    CHECK(session.failures == 1);
    CHECK_NOTHROW(session.controller->ensurePage(19));
    CHECK(session.failures == 2);
    session.gate.failsAtOnce = false;
    session.gate.open();
    for (int i = 0; i < 1000 && !session.state().isComplete(); ++i) { // of the old version
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    CHECK(session.state().isComplete());
    session.change(next);
    session.finish();
    CHECK(session.failures == 2);
}

TEST_CASE("layout: deleting the last paragraph while pages are missing is shown at once") {
    Session late(longText(20));
    late.controller->ensurePage(19);
    late.millisecondsPerLook = 10; // the budget is over at once
    late.change(withText(late.state().document, 1, u"x\nx\nx"));
    REQUIRE_FALSE(late.state().isComplete());
    std::vector<Block> list;
    const BlockList& all = body(late.state().document);
    for (std::size_t i = 0; i + 1 < all.size(); ++i)
        list.push_back(all.at(i));
    late.change(withBody(late.state().document, BlockList(list)));
    CHECK(late.state().isComplete());
}

TEST_CASE("layout: another document names all pages of the one before") {
    Session session(longText(20), true);
    session.finish();
    session.signaled.clear();
    const Document next = longText(4);
    session.full = fullLayout(next);
    session.controller->setDocument(next);
    REQUIRE(session.signaled.size() == 1);
    CHECK(session.signaled.front() == std::pair<std::size_t, std::size_t>(0, 20));
    CHECK(session.controller->pages().size() == session.state().pages.size()); // none of the old ones
    session.finish();
    session.controller->setDocument(session.state().document); // refers to what is replaced
    session.finish();
    CHECK(session.state().pages.size() == 4);
}

TEST_CASE("layout: a new style shows the old pages until the new ones are there") {
    Session session(longText(20), true);
    session.finish();
    const std::vector<Ref<PageLayout>> old = session.state().pages;
    session.change(withLargeText(session.state().document));
    const std::size_t count = session.state().pages.size();
    REQUIRE(count < 5);
    REQUIRE(session.controller->pages().size() == 20);
    CHECK(session.controller->pages()[10] == old[10]);
    session.finish();
    CHECK(session.controller->pages().size() == session.full.pages.size());
}

TEST_CASE("layout: closing during a job, and with a result on its way") {
    constexpr std::size_t count = 2'000;
    {
        const Document document = longText(count);
        Session session(document);
        session.waitForWorker();
        std::atomic<bool> isClosed = false;
        std::jthread opener([&] { // the worker goes on a step at a time while the controller closes
            while (!isClosed)
                if (session.gate.isWaiting())
                    session.gate.letOnePass();
        });
        session.controller.reset();
        isClosed = true;
        CHECK(session.gate.passed < count); // of 10,000 lines
    }
    Session late(longText(20));
    late.waitForWorker();
    late.finishWork();
    late.controller.reset();
    QCoreApplication::processEvents();
}

TEST_CASE("layout: a worker that fails says so, and works again after the next change") {
    Session session(longText(20), true);
    session.gate.fails = true;
    session.waitUntil([&] { return session.failures > 0; });
    CHECK_FALSE(session.state().isComplete());
    session.gate.fails = false;
    session.change(withText(session.state().document, 3, u"xy\nx"));
    session.finish();
    CHECK(session.failures == 1);
}

TEST_CASE("layout: random changes at any time") {
    std::mt19937 random(5); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    Session session(longText(12), true);
    for (int i = 0; i < 300; ++i) {
        Document document = session.state().document;
        const std::uint64_t block = 1 + pick(30);
        if (pick(20) == 0) {
            document = pick(2) == 0 ? withLargeText(document) : [&] {
                document.styles = emptyOf<StyleSheet>();
                return document;
            }();
        } else {
            std::u16string text = u"x";
            for (std::size_t lines = pick(4); lines > 0; --lines)
                text += u"\nx";
            document = withText(document, block, text);
        }
        session.controller->setVisibleEnd(pick(12));
        session.change(document);
        if (pick(4) == 0)
            session.controller->ensureLaidOut({{1 + pick(30)}, 0});
        for (std::size_t events = pick(4); events > 0; --events)
            QCoreApplication::processEvents();
        if (pick(10) == 0)
            session.waitUntil([&] { return session.state().isComplete(); });
    }
    session.finish();
}

TEST_CASE("layout: page numbers come from the worker, and until then those of the last layout show") {
    // Page 2 says where the last paragraph is, and each header how many pages there are.
    Document document = longText(20);
    Paragraph head = p({r(u"P "), pageField(), r(u" of "), countField({}, u"7")});
    head.id = {1000};
    document = withStory(document, Story{{2}, StoryKind::Header, blocks(std::move(head)), {}});
    SectionProps props = *document.finalSection;
    props.headerDefault = StoryId{2};
    props.marginHeader = 0;
    document.finalSection = ref(props);
    document = withBody(document, withParagraph(body(document), {4}, [](Paragraph& each) {
                            const Paragraph other = p({pageRef(u"end", {}, u"5"), r(u"\nx")});
                            each.text = other.text;
                            each.runs = other.runs;
                            each.objects = other.objects;
                        }));
    document = withBookmark(document, u"end", 50);

    Session session(document, false, std::chrono::milliseconds{0}, 1, true);
    const LayoutController& controller = *session.controller;
    CHECK(shown::header(session.state(), 0) == "P 1 of 7@0"); // what was saved
    CHECK_FALSE(controller.isSettled());
    const auto isRight = [&session] {
        return session.state().isComplete() && wrongNumber(session.state()).empty();
    };
    session.gate.open();
    Session::waitUntil(isRight);
    CHECK(shown::header(session.state(), 0) == "P 1 of 20@0");
    CHECK(controller.isSettled());
    CHECK(session.state().document.stories == document.stories);

    // A key on a page: no other page is new, and there is nothing left for the worker.
    const auto settle = [] {
        for (int i = 0; i < 100; ++i)
            QCoreApplication::processEvents();
    };
    settle();
    std::size_t passed = session.gate.passed, signaled = session.signaled.size();
    session.millisecondsPerLook = 0;
    session.controller->setVisibleEnd(100);
    session.change(withText(session.state().document, 30, u"xy\nx"));
    CHECK(isRight());
    CHECK(session.signaled.back() == std::pair<std::size_t, std::size_t>{11, 12});
    settle();
    CHECK(session.gate.passed == passed);
    CHECK(session.signaled.size() == signaled + 1);

    // One that adds a page: at once with the old count, then with the new one.
    const Ref<PageLayout> first = controller.pages()[0];
    session.change(withText(session.state().document, 30, u"xy\nx\nx"));
    REQUIRE(session.state().pages.size() == 21);
    CHECK(shown::header(session.state(), 20) == "P 21 of 20@0");
    CHECK((session.state().isComplete() && !controller.isSettled()));
    CHECK(controller.pages()[0] == first);
    Session::waitUntil(isRight);
    CHECK(shown::header(session.state(), 20) == "P 21 of 21@0");
    CHECK(controller.isSettled());
    signaled = session.signaled.size();
    settle();
    CHECK(session.signaled.size() == signaled); // that is the end of it
    CHECK_FALSE(session.gate.isMixed);
}

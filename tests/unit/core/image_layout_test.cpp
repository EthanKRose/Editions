#include "core/commands/images.h"
#include "core/commands/table_grid.h"
#include "core/commands/text.h"
#include "core/model/validate.h"
#include "support/build.h"
#include "support/commands.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace de::test::image_layout {

namespace {

Image picture(int byte, ImageLayout layout = {}) {
    Image result;
    result.blob = Blob({static_cast<std::byte>(byte)});
    result.pixelWidth = result.pixelHeight = 10;
    result.width = result.height = fromPoints(20);
    result.layout = layout;
    return result;
}
FloatLayout at(std::uint32_t order, WrapMode wrap = WrapMode::Square) {
    FloatLayout result;
    result.wrap = wrap;
    result.stackOrder = order;
    return result;
}
Selection over(std::uint64_t block, std::uint32_t from, std::uint32_t to) {
    return {{{block}, from}, {{block}, to}};
}

struct Session {
    Session(const Document& document, Selection selection) : editor(document) {
        REQUIRE(editor.setSelection(selection).ok());
        editor.setAuthor(u"Ann");
        editor.setTracking(true); // which none of these commands is
    }
    void run(const Result<Transaction>& transaction) {
        INFO((transaction ? std::string() : transaction.error().message));
        REQUIRE(transaction.ok());
        const Document before = editor.document();
        const Selection selection = editor.selection();
        REQUIRE(editor.run(transaction.value()).ok());
        CHECK(validate(editor.document()).empty());
        CHECK(editor.selection() == selection);
        const Document after = editor.document();
        if (transaction.value().steps.empty())
            return;
        REQUIRE(editor.undo());
        CHECK(editor.document() == before);
        REQUIRE(editor.redo());
        CHECK(editor.document() == after);
    }
    ImageLayout layout() const {
        const std::optional<SelectedImage> image = selectedImage(editor.document(), editor.selection());
        REQUIRE(image);
        return image ? image->image->layout : ImageLayout();
    }
    std::vector<std::uint32_t> orders() const {
        std::vector<std::uint32_t> result;
        for (const Block& each : body(editor.document()))
            for (const InlineObject& object : std::get<Ref<Paragraph>>(each)->objects)
                if (const auto& layout = std::get<Ref<Image>>(object)->layout)
                    result.push_back(layout->stackOrder);
        return result;
    }

    Editor editor;
};

std::string reason(const Result<Transaction>& result) { return result ? "" : result.error().message; }

} // namespace

TEST_CASE("a picture in the line that gets text around it stays where the caller sees it") {
    Session s(doc(p({r(u"ab"), obj(picture(1)), r(u"c")}), p({obj(picture(2, at(7)))})), over(1, 2, 3));
    s.run(wrapImage(s.editor.context(), WrapMode::Tight, ImagePlace{500, -60}));
    CHECK(s.editor.undoLabel() == UndoLabel::ImageWrap);
    FloatLayout wanted = at(8, WrapMode::Tight);
    wanted.horizontal = {FloatOrigin::Column, 500, {}};
    wanted.vertical = {FloatOrigin::Paragraph, -60, {}};
    wanted.distanceLeft = wanted.distanceRight = fromPoints(9);
    CHECK(s.layout() == wanted);
    s.run(wrapImage(s.editor.context(), WrapMode::Behind, ImagePlace{1, 1})); // the rest stays
    wanted.wrap = WrapMode::Behind;
    CHECK(s.layout() == wanted);
    CHECK(wrapImage(s.editor.context(), WrapMode::Behind).value().steps.empty());
    s.run(setImageLayout(s.editor.context(), {}));
    CHECK_FALSE(s.layout());
    CHECK(s.editor.document() == doc(p({r(u"ab"), obj(picture(1)), r(u"c")}), p({obj(picture(2, at(7)))})));
}

TEST_CASE("without a place it goes where the paragraph puts it") {
    const auto horizontal = [](Paragraph paragraph) {
        const auto offset = static_cast<std::uint32_t>(paragraph.text.find(objectCharacter));
        Session s(doc(std::move(paragraph)), over(1, offset, offset + 1));
        s.run(wrapImage(s.editor.context(), WrapMode::Square));
        CHECK(s.layout()->vertical == FloatPosition{FloatOrigin::Paragraph, 0, {}});
        return s.layout()->horizontal;
    };
    const auto aligned = [&](Alignment alignment, bool isRightToLeft) {
        Paragraph paragraph = p({obj(picture(1))});
        ParagraphProps props = only(&ParagraphProps::alignment, alignment);
        props.rightToLeft = isRightToLeft;
        paragraph.props = ref(props);
        return horizontal(paragraph);
    };
    const FloatPosition left{FloatOrigin::Column, 0, {}};
    const FloatPosition center{FloatOrigin::Column, 0, FloatAlignment::Center};
    const FloatPosition right{FloatOrigin::Column, 0, FloatAlignment::End};
    CHECK(horizontal(p({r(u"ab"), obj(picture(1))})) == left);
    CHECK(aligned(Alignment::Start, false) == left);
    CHECK(aligned(Alignment::Justify, false) == left);
    CHECK(aligned(Alignment::Center, false) == center);
    CHECK(aligned(Alignment::End, false) == right);
    CHECK(aligned(Alignment::Start, true) == right);
    CHECK(aligned(Alignment::End, true) == left);
}

TEST_CASE("a layout is taken as it is, and moves with its paragraph") {
    Session s(doc(p(u"x"), p({r(u"a"), obj(picture(1))})), over(2, 1, 2));
    FloatLayout layout = at(3, WrapMode::TopAndBottom);
    layout.horizontal = {FloatOrigin::Page, -300, {}};
    layout.vertical = {FloatOrigin::Margin, 0, FloatAlignment::End};
    layout.distanceTop = 40;
    s.run(setImageLayout(s.editor.context(), layout));
    CHECK(s.layout() == layout);
    REQUIRE(s.editor.setSelection(over(1, 0, 0)).ok());
    REQUIRE(s.editor.run(insertText(s.editor.context(), u"new ")).ok());
    REQUIRE(s.editor.run(splitParagraph(s.editor.context())).ok());
    REQUIRE(s.editor.setSelection(over(2, 1, 2)).ok());
    CHECK(s.layout() == layout);

    for (Emu FloatLayout::* const member : {&FloatLayout::distanceTop, &FloatLayout::distanceBottom,
                                            &FloatLayout::distanceLeft, &FloatLayout::distanceRight})
        for (const Emu bad : {Emu{-1}, maxSaneWidth + 1}) {
            FloatLayout wrong = layout;
            wrong.*member = bad;
            CHECK(reason(setImageLayout(s.editor.context(), wrong)) == "a picture cannot be this far away");
        }
    for (FloatPosition FloatLayout::* const member : {&FloatLayout::horizontal, &FloatLayout::vertical}) {
        FloatLayout wrong = layout;
        (wrong.*member).offset = -maxSaneWidth - 1;
        CHECK_FALSE(setImageLayout(s.editor.context(), wrong).ok());
    }
    CHECK_FALSE(wrapImage(Session(doc(p({obj(picture(1))})), over(1, 0, 1)).editor.context(),
                          WrapMode::Square, ImagePlace{maxSaneWidth + 1, 0})
                    .ok());
}

TEST_CASE("the order moves a picture among those on its side of the text") {
    // Four in front of the text, from the back to the front the first, third, second and last, and one
    // behind.
    const Document start =
        doc(p({obj(picture(1, at(2))), obj(picture(2, at(9, WrapMode::Tight)))}), p({obj(picture(3, at(5)))}),
            p({obj(picture(4, at(9, WrapMode::InFront))), obj(picture(5, at(4, WrapMode::Behind)))}),
            p({obj(picture(6))}));
    const auto moved = [&](std::uint64_t block, std::uint32_t offset, StackMove move) {
        Session s(start, over(block, offset, offset + 1));
        s.run(orderImage(s.editor.context(), move));
        return s.orders();
    };
    using Orders = std::vector<std::uint32_t>;
    CHECK(moved(1, 0, StackMove::ToFront) == Orders{10, 5, 2, 9, 4});
    CHECK(moved(1, 0, StackMove::Forward) == Orders{5, 9, 2, 10, 4});
    CHECK(moved(1, 1, StackMove::Forward) == Orders{2, 10, 5, 9, 4});
    CHECK(moved(1, 1, StackMove::Backward) == Orders{2, 5, 9, 10, 4});
    CHECK(moved(3, 0, StackMove::ToBack) == Orders{5, 10, 9, 2, 4});
    for (const auto& [block, offset, move] :
         {std::tuple(1, 0, StackMove::Backward), std::tuple(1, 0, StackMove::ToBack),
          std::tuple(3, 0, StackMove::Forward), std::tuple(3, 0, StackMove::ToFront),
          std::tuple(3, 1, StackMove::ToFront), std::tuple(3, 1, StackMove::Backward)})
        CHECK(moved(static_cast<std::uint64_t>(block), static_cast<std::uint32_t>(offset), move) ==
              Orders{2, 9, 5, 9, 4});

    constexpr std::uint32_t most = std::numeric_limits<std::uint32_t>::max();
    Session s(doc(p({obj(picture(1, at(most))), obj(picture(2, at(most)))})), over(1, 0, 1));
    s.run(orderImage(s.editor.context(), StackMove::ToFront));
    CHECK(s.editor.undoLabel() == UndoLabel::ImageOrder);
    CHECK(s.orders() == Orders{1, 0});
}

TEST_CASE("the layout of a picture is refused with a reason") {
    const std::string none = "no picture is selected";
    Session s(doc(p({r(u"a"), obj(picture(1)), obj(picture(2))})), over(1, 0, 1));
    CHECK(reason(setImageLayout(s.editor.context(), {})) == none);
    CHECK(reason(wrapImage(s.editor.context(), WrapMode::Square)) == none);
    CHECK(reason(orderImage(s.editor.context(), StackMove::ToFront)) == none);
    REQUIRE(s.editor.setSelection(over(1, 1, 3)).ok());
    CHECK(reason(wrapImage(s.editor.context(), WrapMode::Square)) == none);
    REQUIRE(s.editor.setSelection(over(1, 1, 2)).ok());
    CHECK(reason(orderImage(s.editor.context(), StackMove::ToFront)) ==
          "a picture in the line has no other in front of it or behind it");

    for (const StoryKind kind : {StoryKind::Header, StoryKind::Footnote, StoryKind::Comment}) {
        Session other(movedTo(kind, doc(p({obj(picture(1)), obj(picture(2, at(1)))}))), over(1, 0, 1));
        const std::string expected =
            kind == StoryKind::Header ? "" : "a picture in a note or a comment stays in the line";
        CHECK(reason(wrapImage(other.editor.context(), WrapMode::Square)) == expected);
        CHECK(reason(setImageLayout(other.editor.context(), at(2))) == expected);
        REQUIRE(other.editor.setSelection(over(1, 1, 2)).ok());
        other.run(setImageLayout(other.editor.context(), {})); // which is what helps there
        CHECK_FALSE(other.layout());
    }
}

} // namespace de::test::image_layout

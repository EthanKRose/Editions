#include "core/commands/images.h"

#include "core/commands/resolve_revisions.h"
#include "core/model/validate.h"
#include "support/build.h"
#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace de::test::images {

namespace {

Image picture(int byte, std::u16string text = u"a cat") {
    Image result;
    result.blob = Blob({static_cast<std::byte>(byte), std::byte{2}});
    result.pixelWidth = 40;
    result.pixelHeight = 30;
    result.width = fromPoints(20);
    result.height = fromPoints(15);
    result.altText = std::move(text);
    return result;
}

struct Session {
    Session(const Document& document, Selection selection) : editor(document) {
        REQUIRE(editor.setSelection(selection).ok());
        editor.setAuthor(u"Ann");
    }
    void run(const Result<Transaction>& transaction) {
        REQUIRE(transaction.ok());
        const Document before = editor.document();
        REQUIRE(editor.run(transaction.value()).ok());
        CHECK(validate(editor.document()).empty());
        const Document after = editor.document();
        if (transaction.value().steps.empty())
            return;
        REQUIRE(editor.undo());
        CHECK(editor.document() == before);
        REQUIRE(editor.redo());
        CHECK(editor.document() == after);
    }
    const Paragraph& paragraph(std::size_t index = 0) const {
        return get<Paragraph>(editor.document().stories->body()->blocks, index);
    }
    const Image& image(std::size_t index = 0) const {
        return *std::get<Ref<Image>>(paragraph().objects.at(index));
    }

    Editor editor;
};

Selection over(std::uint64_t block, std::uint32_t from, std::uint32_t to) {
    return {{{block}, from}, {{block}, to}};
}

} // namespace

TEST_CASE("a picture replaces the selection, and the caret is behind it") {
    Session s(doc(p(u"abcd")), over(1, 1, 3));
    s.run(insertImage(s.editor.context(), picture(1, u"cat\u0001")));
    CHECK(s.paragraph().text == u"a\uFFFCd");
    CHECK(s.image() == picture(1, u"cat\uFFFD"));
    CHECK(s.editor.selection() == over(1, 2, 2));
}

TEST_CASE("a tracked picture is an insertion") {
    Session s(doc(p(u"abcd")), over(1, 1, 3));
    s.editor.setTracking(true);
    s.run(insertImage(s.editor.context(), picture(1)));
    CHECK(s.paragraph().text == u"abc\uFFFCd");
    s.run(resolveRevisions(s.editor.context(), {}, Resolution::Reject));
    CHECK(s.paragraph().text == u"abcd");
}

TEST_CASE("pictures with equal bytes share them") {
    Session s(doc(table(row(cell(p({r(u"a"), obj(picture(1))})))), p(u"b")), over(5, 0, 0));
    s.run(insertImage(s.editor.context(), picture(1)));
    const Paragraph& inside = get<Paragraph>(
        get<Table>(s.editor.document().stories->body()->blocks, 0).rows[0]->cells[0]->children, 0);
    const Image& old = *std::get<Ref<Image>>(inside.objects[0]);
    const Image& added = *std::get<Ref<Image>>(s.paragraph(1).objects[0]);
    CHECK(added.blob.bytes().data() == old.blob.bytes().data());
    s.run(insertImage(s.editor.context(), picture(9)));
    CHECK(std::get<Ref<Image>>(s.paragraph(1).objects[1])->blob == picture(9).blob);
}

TEST_CASE("a picture with too many pixels or no size is refused") {
    Session s(doc(p(u"a")), over(1, 0, 0));
    const auto refuses = [&s](std::uint32_t pixelWidth, std::uint32_t pixelHeight, Emu width, Emu height) {
        Image image = picture(1);
        image.pixelWidth = pixelWidth;
        image.pixelHeight = pixelHeight;
        image.width = width;
        image.height = height;
        return !insertImage(s.editor.context(), image).ok();
    };
    constexpr std::uint32_t most = std::numeric_limits<std::uint32_t>::max();
    CHECK_FALSE(refuses(10'000, 10'000, 1, 1));
    CHECK(refuses(10'001, 10'000, 1, 1));
    CHECK(refuses(most, most, 1, 1));
    CHECK(refuses(0, 10, 1, 1));
    CHECK(refuses(10, 0, 1, 1));
    CHECK(refuses(10, 10, 0, 1));
    CHECK(refuses(10, 10, 1, -1));
    CHECK(refuses(10, 10, std::numeric_limits<Emu>::max(), 1));
}

TEST_CASE("only a picture that is all of the selection is selected") {
    const Document document = doc(p({r(u"a"), obj(picture(1)), r(u"b"), obj(Break{})}));
    const auto isSelected = [&document](std::uint32_t from, std::uint32_t to) {
        return selectedImage(document, over(1, from, to)).has_value();
    };
    CHECK(isSelected(1, 2));
    CHECK(isSelected(2, 1));
    CHECK_FALSE(isSelected(1, 1));
    CHECK_FALSE(isSelected(0, 1));
    CHECK_FALSE(isSelected(0, 2));
    CHECK_FALSE(isSelected(1, 3));
    CHECK_FALSE(isSelected(3, 4));
    CHECK_FALSE(selectedImage(document, {{{77}, 0}, {{77}, 1}}));
}

TEST_CASE("the selected picture gets another size and text, tracked or not") {
    Session s(doc(p({r(u"a"), obj(picture(1)), obj(picture(2)), r(u"b")})), over(1, 2, 3));
    s.editor.setTracking(true);
    s.run(resizeImage(s.editor.context(), 700, 800));
    s.run(setImageText(s.editor.context(), u"a dog\u0002"));
    Image wanted = picture(2, u"a dog\uFFFD");
    wanted.width = 700;
    wanted.height = 800;
    CHECK(s.image(1) == wanted);
    CHECK(s.image(0) == picture(1));
    CHECK(s.editor.selection() == over(1, 2, 3));
    CHECK_FALSE(s.paragraph().runs.back().marks);
    CHECK(resizeImage(s.editor.context(), 700, 800).value().steps.empty());
    CHECK(setImageText(s.editor.context(), wanted.altText).steps.empty());
    CHECK_FALSE(resizeImage(s.editor.context(), 0, 800).ok());

    REQUIRE(s.editor.setSelection(over(1, 0, 1)).ok());
    CHECK(resizeImage(s.editor.context(), 1, 1).value().steps.empty());
    CHECK(setImageText(s.editor.context(), u"x").steps.empty());
}

} // namespace de::test::images

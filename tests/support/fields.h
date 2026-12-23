#pragma once

#include "core/edit/step.h"
#include "core/style/default_document.h"
#include "support/build.h"
#include "support/notation.h"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>

// Builders for tests of fields, on top of support/build.h.
namespace de::test {

// A field with a plain saved result.
inline Piece field(FieldKind kind, std::u16string instruction, std::u16string target, std::u16string saved) {
    Field result;
    result.spec = {kind, std::move(instruction), std::move(target), false};
    result.cached = slice({r(std::move(saved))});
    return obj(std::move(result));
}
// A caption number that was 9 when it was saved.
inline Piece seq(const std::u16string& switches = {}, const std::u16string& name = u"Figure") {
    return field(FieldKind::Seq, u" SEQ " + name + u" " + switches, name, u"9");
}
// A cross-reference.
inline Piece refTo(const std::u16string& bookmark, const std::u16string& switches = {}) {
    return field(FieldKind::Ref, u" REF " + bookmark + u" " + switches, bookmark, u"saved");
}

inline Piece deleted(Piece piece) {
    RevisionMarks marks;
    marks.deleted = ChangeMark{ref(RevisionInfo{u"Ann", "2026"}), {}};
    piece.run.marks = ref(std::move(marks));
    return piece;
}

// The paragraph in this style.
inline Paragraph styled(const StyleId& style, Paragraph paragraph) {
    ParagraphProps props = *paragraph.props;
    props.style = style;
    paragraph.props = ref(std::move(props));
    return paragraph;
}

// The content with the built-in styles.
template <class... Parts> Document builtIn(Parts... parts) {
    Document result = doc(std::move(parts)...);
    const Document styles = defaultDocument(PageSize::A4);
    result.styles = styles.styles;
    result.finalSection = styles.finalSection;
    return result;
}

// The document with one more anchor, whose ID is the next one.
inline Document withAnchor(Document document, Position start, Position end, AnchorPayload payload,
                           AnchorKind kind = AnchorKind::Bookmark) {
    const AnchorId id{document.anchors->size() + 1};
    const auto done =
        applyStep(document, SetAnchor{id, AnchorRecord{{id, kind, start, end}, ref(std::move(payload))}});
    if (!done)
        throw std::invalid_argument(done.error().message);
    return document;
}
inline Document withBookmark(const Document& document, std::u16string name, Position start, Position end) {
    return withAnchor(document, start, end, {std::move(name), {}, {}});
}
// Over all text of one paragraph.
inline Document withBookmark(const Document& document, std::u16string name, std::uint64_t block) {
    const auto length = static_cast<std::uint32_t>(paragraphsOf(document).at({block})->text.size());
    return withBookmark(document, std::move(name), {{block}, 0}, {{block}, length});
}

} // namespace de::test

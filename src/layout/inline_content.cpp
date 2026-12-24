#include "layout/inline_content.h"

#include "core/base/document_limits.h"
#include "core/text/graphemes.h"
#include "layout/run_font.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

namespace de {

namespace {

// The tracked changes of content in a field with changes of its own, which go first.
Ref<RevisionMarks> combined(const Ref<RevisionMarks>& outer, const Ref<RevisionMarks>& inner) {
    if (!outer || !inner)
        return outer ? outer : inner;
    RevisionMarks result = *outer;
    if (!result.inserted)
        result.inserted = inner->inserted;
    if (!result.deleted)
        result.deleted = inner->deleted;
    if (!result.formatted)
        result.formatted = inner->formatted;
    return std::make_shared<const RevisionMarks>(std::move(result));
}

using Kind = InlineItem::Kind;
Kind kindOf(const Ref<Break>& object) {
    return object->kind == BreakKind::Page ? Kind::PageBreak : Kind::ColumnBreak;
}
Kind kindOf(const Ref<Image>& /*object*/) { return Kind::Image; }
Kind kindOf(const Ref<NoteRef>& /*object*/) { return Kind::Note; }
Kind kindOf(const Ref<OpaqueInline>& /*object*/) { return Kind::Opaque; }
Kind kindOf(const Ref<Field>& /*object*/) { return Kind::Opaque; } // never an item

bool isMarker(const InlineObject& object) {
    const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object);
    return opaque && (*opaque)->role != MarkerRole::None;
}

class Builder {
public:
    Builder(const Document& document, const Paragraph& paragraph, const DerivedData& derived,
            RevisionView view, StyleResolver& resolver, const TablePlace& place)
        : document_(document), paragraph_(paragraph), derived_(derived), view_(view), resolver_(resolver),
          place_(place) {}

    InlineContent build() {
        content_.map = OffsetMap(paragraph_.text);
        add(paragraph_.text, paragraph_.runs, paragraph_.objects, nullptr, 0);
        return std::move(content_);
    }

private:
    std::uint32_t length() const { return static_cast<std::uint32_t>(content_.text.size()); }

    // The look of a run in content with these changes around it, or nothing if the run is not shown.
    std::optional<SpanLook> lookOf(const Run& run, const Ref<RevisionMarks>& around) {
        if (view_ == RevisionView::Final && run.marks && run.marks->deleted)
            return {};
        SpanLook look;
        look.missingTarget = missingTarget_;
        look.props = resolver_.run(document_, paragraph_.props, run.props, place_);
        if (look.props->hidden.value_or(false))
            return {};
        if (view_ == RevisionView::AllMarkup)
            look.marks = combined(around, run.marks);
        return look;
    }

    // Shows the text of the paragraph, at depth 0, or of a saved result.
    void add(std::u16string_view text, const std::vector<Run>& runs, const std::vector<InlineObject>& objects,
             const Ref<RevisionMarks>& around, std::size_t depth) {
        const auto map = [&](std::size_t model, std::size_t display) {
            if (depth == 0)
                content_.map.append(static_cast<std::uint32_t>(model), static_cast<std::uint32_t>(display));
        };
        auto object = objects.begin();
        std::uint32_t offset = 0;
        for (const Run& run : runs) {
            const std::u16string_view all = text.substr(offset, run.end - offset);
            const std::optional<SpanLook> look = lookOf(run, around);
            if (!look) {
                object += std::ranges::count(all, objectCharacter);
                map(all.size(), 0);
                offset = run.end;
                continue;
            }
            while (offset < run.end) {
                const std::u16string_view rest = text.substr(offset, run.end - offset);
                const std::size_t plain = std::min(rest.find(objectCharacter), rest.size());
                addText(rest.substr(0, plain), *look, depth == 0);
                offset += static_cast<std::uint32_t>(plain);
                if (plain == rest.size())
                    break;
                const std::uint32_t before = length();
                addObject(*object++, *look, offset, depth);
                map(1, length() - before);
                ++offset;
            }
        }
    }

    void addObject(const InlineObject& object, const SpanLook& look, std::uint32_t offset,
                   std::size_t depth) {
        if (const auto* field = std::get_if<Ref<Field>>(&object)) {
            if (depth == 0)
                addField(**field, look, offset);
            else if (depth <= DocumentLimits().fieldNesting)
                addSaved(**field, look, depth);
        } else if (!isMarker(object)) {
            const Kind kind = std::visit([](const auto& held) { return kindOf(held); }, object);
            content_.items.push_back({length(), kind, object});
            append(std::u16string_view(&objectCharacter, 1), look);
        }
    }

    // A field of the paragraph itself.
    void addField(const Field& field, const SpanLook& look, std::uint32_t offset) {
        const FieldValue* value = derived_.value(paragraph_.id, offset);
        missingTarget_ = value && value->missingTarget;
        InlineField shown{offset,
                          length(),
                          0,
                          showsSaved(value),
                          missingTarget_,
                          derived_.extraWidth(paragraph_.id, offset)};
        if (shown.isSaved) {
            addSaved(field, look, 0);
            const bool isReference = missingTarget_ || field.spec.kind == FieldKind::Ref;
            if (isReference && length() == shown.begin)
                addText(missingReference, {look.props, look.marks, true});
        } else {
            SpanLook own = look;
            own.missingTarget = missingTarget_;
            for (const Run& run : field.cached.runs) {
                const bool isDeleted = run.marks && run.marks->deleted;
                if (const auto first = isDeleted ? std::nullopt : lookOf(run, nullptr)) {
                    own.props = first->props;
                    break;
                }
            }
            addWidened(value->text, own, shown.extraWidth.value_or(0));
        }
        missingTarget_ = false;
        shown.end = length();
        content_.fields.push_back(shown);
    }

    void addWidened(const std::u16string& text, SpanLook look, Emu extra) {
        const std::size_t before = text.empty() ? 0 : text.size() - 1; // the last letter takes the rest
        look.extraSpacing = before == 0 ? 0 : extra / static_cast<Emu>(before + 1);
        extra -= look.extraSpacing * static_cast<Emu>(before);
        addText(std::u16string_view(text).substr(0, before), look);
        look.extraSpacing = extra;
        addText(std::u16string_view(text).substr(before), look);
    }

    // `depth` is that of the text the field stands in.
    void addSaved(const Field& field, const SpanLook& look, std::size_t depth) {
        const InlineSlice& saved = field.cached;
        add(saved.text, saved.runs, saved.objects, look.marks, depth + 1);
    }

    // Text without objects. `isMapped`: it stands in the paragraph itself.
    void addText(std::u16string_view text, const SpanLook& look, bool isMapped = false) {
        const bool isCaps = look.props->caps.value_or(false);
        if (!isCaps && !look.props->smallCaps.value_or(false)) {
            addShown(text, look);
            if (isMapped)
                content_.map.append(static_cast<std::uint32_t>(text.size()),
                                    static_cast<std::uint32_t>(text.size()));
            return;
        }
        const UpperText upper = upperCase(text);
        std::size_t at = 0;
        for (const UpperText::Part& part : upper.parts) {
            SpanLook own = look;
            own.isSmall = part.isChanged && !isCaps;
            addShown(std::u16string_view(upper.text).substr(at, part.upperLength), own);
            at += part.upperLength;
            if (isMapped)
                content_.map.append(part.length, part.upperLength);
        }
    }

    void addShown(std::u16string_view text, const SpanLook& look) {
        for (std::size_t i = 0; i < text.size(); ++i)
            if (text[i] == u'\t' || text[i] == u'\n')
                content_.items.push_back({length() + static_cast<std::uint32_t>(i),
                                          text[i] == u'\t' ? Kind::Tab : Kind::LineBreak,
                                          {}});
        append(text, look);
    }

    void append(std::u16string_view text, const SpanLook& look) {
        const bool isComplex = look.props->rightToLeft.value_or(false);
        std::size_t begin = 0;
        for (std::size_t at = 0; at < text.size();) {
            char32_t c = text[at];
            std::size_t units = 1;
            if (c >= 0xD800 && c < 0xDC00 && at + 1 < text.size() && text[at + 1] >= 0xDC00 &&
                text[at + 1] < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10U) + (text[at + 1] - 0xDC00U);
                units = 2;
            }
            const FontSlot slot = isComplex ? FontSlot::Complex : fontSlot(c).value_or(slot_);
            if (slot != slot_) {
                addSpan(at - begin, look);
                begin = at;
                slot_ = slot;
            }
            at += units;
        }
        addSpan(text.size() - begin, look);
        content_.text += text;
    }

    // The next units have this look, and the font of slot_.
    void addSpan(std::size_t units, const SpanLook& look) {
        if (units == 0)
            return;
        std::vector<StyledSpan>& spans = content_.spans;
        const std::uint32_t begin = spans.empty() ? 0 : spans.back().end;
        const std::uint32_t end = begin + static_cast<std::uint32_t>(units);
        const bool isSameLook = !spans.empty() && content_.looks.back() == look;
        if (isSameLook && spanSlot_ == slot_) {
            spans.back().end = end;
            return;
        }
        spanSlot_ = slot_;
        StyledSpan span = spanFor(*look.props, slot_, look.isSmall);
        if (isSameLook && spans.back().font == span.font && spans.back().language == span.language) {
            spans.back().end = end; // the spacing is the same for all scripts
            return;
        }
        span.letterSpacing += look.extraSpacing;
        span.begin = begin;
        span.end = end;
        spans.push_back(std::move(span));
        content_.looks.push_back(look);
    }

    const Document& document_;
    const Paragraph& paragraph_;
    const DerivedData& derived_;
    const RevisionView view_;
    StyleResolver& resolver_;
    const TablePlace& place_;
    InlineContent content_;
    bool missingTarget_ = false;          // while the saved result of a reference to nothing is added
    FontSlot slot_ = FontSlot::Ascii;     // of the last character
    FontSlot spanSlot_ = FontSlot::Ascii; // of the text that was last added to a span
};

} // namespace

bool operator==(const SpanLook& a, const SpanLook& b) {
    return a.missingTarget == b.missingTarget && a.isSmall == b.isSmall && a.extraSpacing == b.extraSpacing &&
           isEqual(a.props, b.props) && isEqual(a.marks, b.marks);
}

bool InlineItem::isNumberedNote() const {
    return kind == Kind::Note && !std::get<Ref<NoteRef>>(object)->customMark;
}

bool operator==(const InlineItem& a, const InlineItem& b) {
    return a.offset == b.offset && a.kind == b.kind && a.object == b.object;
}

bool operator==(const InlineContent& a, const InlineContent& b) {
    return a.text == b.text && a.spans == b.spans && a.looks == b.looks && a.items == b.items &&
           a.fields == b.fields && a.map == b.map;
}

std::u16string shownText(std::u16string_view text, const RunProps& run) {
    return run.caps.value_or(false) || run.smallCaps.value_or(false) ? upperCase(text).text
                                                                     : std::u16string(text);
}

bool showsSaved(const FieldValue* value) {
    return !value || (value->missingTarget && value->text != missingReference);
}

InlineContent inlineContent(const Document& document, const Paragraph& paragraph, const DerivedData& derived,
                            RevisionView view, StyleResolver& resolver, const TablePlace& place) {
    return Builder(document, paragraph, derived, view, resolver, place).build();
}

} // namespace de

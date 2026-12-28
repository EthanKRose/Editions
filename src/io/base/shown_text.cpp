#include "io/base/shown_text.h"

#include "core/commands/resolve_revisions.h"
#include "core/edit/editor.h"
#include "core/style/default_document.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>
#include <variant>

namespace de {

namespace {

Document accepted(const Document& document) {
    Editor editor(document);
    const Transaction all = resolveRevisions(editor.context(), {}, Resolution::Accept);
    return all.steps.empty() || !editor.run(all) ? document : editor.document();
}

// Its saved result. Recurses with the nesting of fields, which importers and commands cap (SPEC 8.6).
std::u16string savedText(const InlineSlice& saved) {
    std::u16string result;
    std::size_t object = 0;
    for (const char16_t unit : saved.text) {
        if (unit != objectCharacter)
            result += unit;
        else if (const auto* field = std::get_if<Ref<Field>>(&saved.objects[object++]))
            result += savedText((*field)->cached);
    }
    return result;
}

bool isPageOfNewDocument(const SectionProps& section) {
    // As a .docx file has it, in twentieths of a point.
    const auto asInFiles = [](SectionProps page) {
        for (auto* each : {&page.headerDefault, &page.headerFirst, &page.headerEven, &page.footerDefault,
                           &page.footerFirst, &page.footerEven})
            each->reset(); // counted as what they are
        constexpr Emu twip = fromPoints(1) / 20;
        for (auto* each :
             {&page.pageWidth, &page.pageHeight, &page.marginTop, &page.marginBottom, &page.marginLeft,
              &page.marginRight, &page.marginHeader, &page.marginFooter, &page.gutter})
            *each = (each->value_or(0) + twip / 2) / twip;
        return page;
    };
    const SectionProps page = asInFiles(section);
    return page == asInFiles(*defaultDocument(PageSize::A4).finalSection) ||
           page == asInFiles(*defaultDocument(PageSize::Letter).finalSection);
}

// Whether text without any formatting looks as in a new document.
bool hasUsualLook(const StyleSheet& sheet) {
    static const Document usual = defaultDocument(PageSize::A4);
    const Ref<Style> normal = sheet.find("Normal"), other = usual.styles->find("Normal");
    return normal && *normal == *other && *sheet.defaultRun == *usual.styles->defaultRun &&
           *sheet.defaultParagraph == *usual.styles->defaultParagraph;
}

} // namespace

ShownDocument::ShownDocument(const Document& document, ShownFor purpose)
    : purpose_(purpose), document_(accepted(document)), fields_(computeFieldValues(document_)) {
    countParts(document);
}

void ShownDocument::countParts(const Document& before) {
    if (document_.stories != before.stories || document_.finalSection != before.finalSection)
        lose(u"tracked changes, which are accepted");
    for ([[maybe_unused]] const Comment& each : document_.comments->all())
        lose(u"comments");
    if (std::ranges::any_of(document_.stories->all(), [](const Ref<Story>& each) {
            return each->kind == StoryKind::Header || each->kind == StoryKind::Footer;
        }))
        lose(u"headers and footers");
    for (std::size_t i = 0; i < document_.anchors->size(); ++i)
        if (document_.anchors->anchors()[i].kind == AnchorKind::Bookmark &&
            !document_.anchors->payload(i)->name.starts_with(u'_')) // hidden
            lose(u"bookmarks");
    if (purpose_ == ShownFor::Formatting)
        return;
    if (!isPageOfNewDocument(*document_.finalSection))
        lose(u"page setup");
    if (!hasUsualLook(*document_.styles))
        lose(u"formatting of text");
}

std::vector<ShownPiece> ShownDocument::piecesOf(const Paragraph& paragraph, const TablePlace& place) {
    const bool isFormatted = purpose_ == ShownFor::Formatting;
    if (paragraph.mark.sectionBreak && !isFormatted)
        lose(u"page setup");
    std::vector<ShownPiece> result;
    std::uint32_t start = 0;
    std::size_t object = 0;
    for (const Run& run : paragraph.runs) {
        ShownPiece like;
        like.direct = run.props;
        like.link = run.link;
        like.look = resolver_.run(document_, paragraph.props, run.props, place);
        const bool isHidden = !isFormatted && like.look->hidden.value_or(false);
        if (isHidden)
            lose(u"hidden text");
        const std::u16string_view text(paragraph.text);
        std::u16string seen;
        const auto flush = [&] {
            if (seen.empty())
                return;
            result.push_back(like);
            result.back().text = std::exchange(seen, {});
        };
        for (std::uint32_t at = start; at < run.end; ++at) {
            if (text[at] != objectCharacter) {
                seen += text[at];
                continue;
            }
            const InlineObject& held = paragraph.objects[object++];
            if (isHidden)
                continue;
            if (const auto* image = std::get_if<Ref<Image>>(&held)) {
                flush();
                result.push_back(like);
                result.back().image = *image;
            } else if (const auto* field = std::get_if<Ref<Field>>(&held)) {
                lose(u"fields, which stay as text");
                const FieldValue* const value = fields_.find(paragraph.id, at);
                seen += value ? value->text : savedText((*field)->cached);
            } else if (std::holds_alternative<Ref<NoteRef>>(held)) {
                lose(u"notes");
            } else if (const auto* broken = std::get_if<Ref<Break>>(&held)) {
                const bool isPage = (*broken)->kind == BreakKind::Page;
                if (isPage || isFormatted) {
                    flush();
                    result.push_back(like);
                    (isPage ? result.back().isPageBreak : result.back().isColumnBreak) = true;
                } else {
                    lose(u"page setup");
                }
            } else if (const auto& opaque = *std::get<Ref<OpaqueInline>>(held);
                       opaque.role == MarkerRole::None) {
                lose(u"content that Editions keeps but does not know");
            } else if (opaque.role == MarkerRole::FieldBegin) {
                lose(u"fields, which stay as text");
            }
        }
        if (isHidden)
            seen.clear();
        flush();
        start = run.end;
    }
    return result;
}

TablePlace placeOf(const Table& table, std::uint32_t row, std::uint32_t column) {
    return {table.props, row, static_cast<std::uint32_t>(table.rows.size()), column,
            static_cast<std::uint32_t>(table.rows[row]->cells.size())};
}

} // namespace de

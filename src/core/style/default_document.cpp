#include "core/style/default_document.h"

#include <string>
#include <utility>
#include <vector>

namespace de {

namespace {

constexpr Emu emuPerMillimetre = 36000;
constexpr Emu margin = 914400; // 2.54 cm

template <class T> Ref<T> share(T value) { return std::make_shared<const T>(std::move(value)); }

Style make(StyleId id, std::u16string name, StyleKind kind = StyleKind::Paragraph) {
    Style style;
    style.id = std::move(id);
    style.name = std::move(name);
    style.kind = kind;
    if (kind == StyleKind::Paragraph)
        style.basedOn = "Normal";
    return style;
}

std::vector<Style> builtInStyles(Emu textWidth) {
    std::vector<Style> styles;
    const auto add = [&styles](const Style& style) { styles.push_back(style); };
    const auto gallery = [](Style& style, std::int32_t priority) {
        style.quickStyle = true;
        style.priority = priority;
    };

    Style normal = make("Normal", u"Normal");
    normal.basedOn.reset();
    normal.isDefault = true;
    gallery(normal, 0);
    ParagraphProps normalParagraph;
    normalParagraph.spaceAfter = fromPoints(6);
    normal.paragraph = share(normalParagraph);
    add(normal);

    // Keeps with the next paragraph and is followed by Normal.
    const auto heading = [&](StyleId id, std::u16string name, double points, double before) {
        Style style = make(std::move(id), std::move(name));
        style.next = "Normal";
        ParagraphProps paragraph;
        paragraph.keepWithNext = paragraph.keepLinesTogether = true;
        paragraph.spaceBefore = fromPoints(before);
        style.paragraph = share(paragraph);
        RunProps run;
        run.size = run.sizeComplex = fromPoints(points);
        run.bold = run.boldComplex = true;
        style.run = share(run);
        return style;
    };

    Style title = heading("Title", u"Title", 22, 0);
    gallery(title, 10);
    add(title);

    const double sizes[] = {16, 14, 12, 11, 11, 11};
    for (std::uint32_t level = 0; level < 6; ++level) {
        const std::string number = std::to_string(level + 1);
        const char16_t digit = static_cast<char16_t>(u'1' + level);
        Style style = heading("Heading" + number, std::u16string(u"heading ") + digit, sizes[level],
                              level == 0 ? 18 : 12);
        gallery(style, 9);
        ParagraphProps paragraph = *style.paragraph;
        paragraph.outlineLevel = level;
        style.paragraph = share(paragraph);
        if (level >= 4) { // the two smallest differ from the text by slant
            RunProps run = *style.run;
            run.italic = run.italicComplex = true;
            run.bold = run.boldComplex = level == 4;
            style.run = share(run);
        }
        add(style);
    }

    Style list = make("ListParagraph", u"List Paragraph");
    gallery(list, 34);
    ParagraphProps listParagraph;
    listParagraph.indentStart = fromPoints(36);
    listParagraph.contextualSpacing = true;
    list.paragraph = share(listParagraph);
    add(list);

    Style caption = make("Caption", u"caption");
    gallery(caption, 35);
    caption.next = "Normal";
    RunProps captionRun;
    captionRun.size = captionRun.sizeComplex = fromPoints(9);
    captionRun.italic = captionRun.italicComplex = true;
    caption.run = share(captionRun);
    add(caption);

    for (std::uint32_t level = 1; level <= 3; ++level)
        add(contentsStyle(level, textWidth));

    // One line of text with stops in the middle and at the end.
    for (const auto& [id, name] : {std::pair{"Header", u"header"}, std::pair{"Footer", u"footer"}}) {
        Style style = make(id, name);
        ParagraphProps paragraph;
        paragraph.spaceAfter = Emu{0};
        paragraph.tabs = std::vector<TabStop>{{textWidth / 2, TabKind::Center, TabLeader::None},
                                              {textWidth, TabKind::End, TabLeader::None}};
        style.paragraph = share(paragraph);
        add(style);
    }

    for (const auto& [id, name] :
         {std::pair{"FootnoteText", u"footnote text"}, std::pair{"CommentText", u"annotation text"}}) {
        Style style = make(id, name);
        ParagraphProps paragraph;
        paragraph.spaceAfter = Emu{0};
        style.paragraph = share(paragraph);
        RunProps run;
        run.size = run.sizeComplex = fromPoints(10);
        style.run = share(run);
        add(style);
    }

    Style font = make("DefaultParagraphFont", u"Default Paragraph Font", StyleKind::Character);
    font.isDefault = true;
    font.priority = 1;
    add(font);

    Style reference = make("FootnoteReference", u"footnote reference", StyleKind::Character);
    RunProps referenceRun;
    referenceRun.verticalPosition = VerticalPosition::Superscript;
    reference.run = share(referenceRun);
    add(reference);

    Style hyperlink = make("Hyperlink", u"Hyperlink", StyleKind::Character);
    RunProps hyperlinkRun;
    hyperlinkRun.color = Color{false, 0x0563C1};
    hyperlinkRun.underline = Underline{};
    hyperlink.run = share(hyperlinkRun);
    add(hyperlink);

    Style table = make("TableNormal", u"Normal Table", StyleKind::Table);
    table.isDefault = true;
    table.priority = 99;
    TableProps tableProps;
    tableProps.marginTop = tableProps.marginBottom = Emu{0};
    tableProps.marginStart = tableProps.marginEnd = fromTwips(108);
    table.table = share(tableProps);
    add(table);

    return styles;
}

} // namespace

Style contentsStyle(std::uint32_t level, Emu textWidth) {
    const char16_t digit = static_cast<char16_t>(u'0' + level);
    Style style = make("TOC" + std::to_string(level), std::u16string(u"toc ") + digit);
    style.next = "Normal";
    style.priority = 39;
    ParagraphProps paragraph;
    paragraph.indentStart = fromPoints(11.0 * (level - 1));
    paragraph.spaceAfter = fromPoints(3);
    paragraph.tabs = std::vector<TabStop>{{textWidth, TabKind::End, TabLeader::Dot}};
    style.paragraph = share(paragraph);
    return style;
}

Document defaultDocument(PageSize size) {
    const bool a4 = size == PageSize::A4;
    SectionProps section;
    section.pageWidth = a4 ? 210 * emuPerMillimetre : fromPoints(612);
    section.pageHeight = a4 ? 297 * emuPerMillimetre : fromPoints(792);
    section.marginTop = section.marginBottom = section.marginLeft = section.marginRight = margin;
    section.marginHeader = section.marginFooter = margin / 2;

    StyleSheet sheet;
    ParagraphProps paragraphDefaults;
    paragraphDefaults.widowControl = true;
    sheet.defaultParagraph = share(paragraphDefaults);
    RunProps runDefaults;
    runDefaults.fontAscii = runDefaults.fontHighAnsi = runDefaults.fontEastAsia = runDefaults.fontComplex =
        u"Arial";
    runDefaults.size = runDefaults.sizeComplex = fromPoints(11);
    runDefaults.kerningFrom = fromPoints(1); // all text
    sheet.defaultRun = share(runDefaults);
    for (Style& style : builtInStyles(*section.pageWidth - 2 * margin))
        sheet.styles.push_back(share(std::move(style)));

    Paragraph empty;
    empty.id = {1};
    const Story body{{1}, StoryKind::Body, BlockList(std::vector<Block>{share(std::move(empty))}), {}};

    Document document;
    document.stories = share(StoryMap({share(body)}));
    document.styles = share(std::move(sheet));
    document.finalSection = share(std::move(section));
    return document;
}

} // namespace de

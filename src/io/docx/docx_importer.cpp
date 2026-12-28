#include "io/docx/docx_importer.h"

#include "core/model/validate.h"
#include "io/docx/comments_reader.h"
#include "io/docx/docx_reading.h"
#include "io/docx/not_shown.h"
#include "io/docx/notes_reader.h"
#include "io/docx/property_rules.h"
#include "io/docx/story_reader.h"
#include "io/docx/theme_fonts.h"
#include "io/docx/word_names.h"

#include <memory>
#include <new>
#include <optional>
#include <string>
#include <utility>

namespace de {

namespace {

Error noDocument(const Part& part) {
    return {ErrorCode::InvalidArgument, "the text of the document is damaged", part.entry.name};
}

// The part that the main one names with a relationship of this type, if there is one. One that is damaged or
// not there is reported.
struct FoundPart {
    std::unique_ptr<OpenPart> part;
    bool isDamaged = false;
};
FoundPart openPart(const PartReading& main, std::string_view type, std::string_view uri,
                   std::string_view root) {
    DocxReading& reading = main.document;
    FoundPart result;
    bool isFirst = true;
    for (const Relationship& each : reading.package.relationships(main.name)) {
        if (each.type != type)
            continue;
        if (!std::exchange(isFirst, false)) {
            reading.add(LossSeverity::Approximated, LossCode::Repeated, each.target);
            continue;
        }
        const Part* const part = main.target(each);
        if (part == nullptr)
            reading.addDamaged(each.target);
        else if (auto xml = reading.xmlOf(*part, uri, {root}))
            result.part = std::make_unique<OpenPart>(OpenPart{std::move(*xml), PartReading(reading, *part)});
        result.isDamaged = !result.part;
    }
    return result;
}

// Reads it by read(root, part).
template <class Read>
void readPartOf(const PartReading& main, std::string_view type, std::string_view uri, std::string_view root,
                const Read& read) {
    if (FoundPart found = openPart(main, type, uri, root); found.part)
        read(found.part->xml.root(), found.part->reading);
}

std::string officeType(std::string_view kind) {
    return std::string(relationshipUri) + "/" + std::string(kind);
}

// All about comments but their text and their places.
void readThreads(const PartReading& main, CommentsReader& comments) {
    const std::string types = "http://schemas.microsoft.com/office/";
    readPartOf(main, types + "2011/relationships/commentsExtended", word2012Uri, "commentsEx",
               [&](const XmlElement& root, PartReading& inside) { comments.readExtended(root, inside); });
    readPartOf(main, types + "2016/09/relationships/commentsIds", commentIdsUri, "commentsIds",
               [&](const XmlElement& root, PartReading& inside) { comments.readIds(root, inside); });
    readPartOf(main, types + "2018/08/relationships/commentsExtensible", commentsExtensibleUri,
               "commentsExtensible",
               [&](const XmlElement& root, PartReading& inside) { comments.readExtensible(root, inside); });
    comments.joinThreads();
}

// The two that a theme needs to choose fonts: of East Asia, and of complex scripts.
std::pair<std::string, std::string> themeLanguagesOf(const XmlElement& settings) {
    const XmlElement languages = settings.child(wordUri, "themeFontLang");
    if (!languages)
        return {};
    return {std::string(languages.attribute(wordUri, "eastAsia").value_or("")),
            std::string(languages.attribute(wordUri, "bidi").value_or(""))};
}

ImportResult readDocument(const std::shared_ptr<const OpcPackage>& package, const Limits& limits,
                          const CancelToken& cancel) {
    const Part& main = *package->mainPart(); // which a package that was read has
    DocxReading reading{*package, limits, cancel};
    ImportResult result;
    Document& document = result.document;
    document.original = package;
    result.isTemplate = main.contentType.find("template") != std::string::npos;

    PartReading part(reading, main);
    DocSettings settings;
    std::pair<std::string, std::string> languages;
    readPartOf(part, officeType("settings"), wordUri, "settings",
               [&](const XmlElement& root, PartReading& inside) {
                   settings = readSettings(root, inside);
                   languages = themeLanguagesOf(root);
               });
    readPartOf(part, officeType("theme"), drawingUri, "theme",
               [&](const XmlElement& root, PartReading& /*inside*/) {
                   reading.theme = themeFontsOf(root, languages.first, languages.second);
               });
    readPartOf(part, officeType("numbering"), wordUri, "numbering",
               [&](const XmlElement& root, PartReading& inside) {
                   document.numbering = std::make_shared<const Numbering>(readNumbering(root, inside));
               });
    readPartOf(part, officeType("styles"), wordUri, "styles",
               [&](const XmlElement& root, PartReading& inside) {
                   document.styles = std::make_shared<const StyleSheet>(readStyles(root, inside));
               });
    reading.areStylesKnown = true;

    const std::optional<XmlDocument> xml = reading.xmlOf(main, wordUri, {"document"});
    const XmlElement body = xml ? xml->root().child(wordUri, "body") : XmlElement();
    if (!xml || !body)
        throw ReadingStopped(noDocument(main));
    PropElement around(xml->root(), part, settings.unknown);
    around.children(documentRules(), settings, {"body"});
    around.finish();
    document.settings = std::make_shared<const DocSettings>(std::move(settings));

    const StoryId bodyId = reading.newStory();
    FoundPart notesPart = openPart(part, officeType("footnotes"), wordUri, "footnotes");
    NotesReader notes(std::move(notesPart.part), reading);
    reading.notes = notesPart.isDamaged ? nullptr : &notes;
    FoundPart commentsPart = openPart(part, officeType("comments"), wordUri, "comments");
    CommentsReader comments(std::move(commentsPart.part), reading);
    reading.comments = commentsPart.isDamaged ? nullptr : &comments;
    if (reading.comments != nullptr)
        readThreads(part, comments);

    reading.stories.push_back(std::make_shared<const Story>(
        Story{bodyId, StoryKind::Body, StoryReader(part, StoryKind::Body).read(body), main.entry.name}));

    XmlElement last;
    for (XmlElement child = body.firstChild(); child; child = child.next())
        last = child;
    if (last && last.is(wordUri, "sectPr"))
        document.finalSection = readSectionProps(last, part);

    notes.readStories();
    document.comments = std::make_shared<const CommentTable>(comments.readStories());
    document.stories = std::make_shared<const StoryMap>(std::move(reading.stories));
    document.anchors = std::make_shared<const AnchorTable>(std::move(reading.anchors));
    reportNotShown(document, reading);
    reading.addUnreadDamage();
    result.report = std::move(reading.report);
    result.isPartial = !reading.damaged.empty();
    return result;
}

} // namespace

ThemeFonts themeOf(const OpcPackage& package, const CancelToken& cancel) {
    const Limits limits;
    DocxReading reading{package, limits, cancel}; // its report was made when the file was opened
    const PartReading main(reading, *package.mainPart());
    std::pair<std::string, std::string> languages;
    ThemeFonts result;
    readPartOf(main, officeType("settings"), wordUri, "settings",
               [&](const XmlElement& root, PartReading& /*inside*/) { languages = themeLanguagesOf(root); });
    readPartOf(main, officeType("theme"), drawingUri, "theme",
               [&](const XmlElement& root, PartReading& /*inside*/) {
                   result = themeFontsOf(root, languages.first, languages.second);
               });
    return result;
}

Result<ImportResult> DocxImporter::read(ByteSource& source, const Limits& limits, const CancelToken& cancel) {
    try {
        auto package = OpcPackage::read(source, limits, cancel);
        if (!package)
            return package.error();
        return read(std::make_shared<const OpcPackage>(std::move(package).value()), limits, cancel);
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "open a document"};
    }
}

Result<ImportResult> DocxImporter::read(const std::shared_ptr<const OpcPackage>& package,
                                        const Limits& limits, const CancelToken& cancel) {
    try {
        ImportResult result = readDocument(package, limits, cancel);
        // Whatever the file, nobody gets a document that breaks the rules of the model.
        const std::vector<Violation> violations = validate(result.document);
        if (!violations.empty())
            return Error{ErrorCode::InvalidArgument, std::string(invalidDocument),
                         violations.front().message};
        return result;
    } catch (const ReadingStopped& stopped) {
        return stopped.error;
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "open a document"};
    }
}

} // namespace de

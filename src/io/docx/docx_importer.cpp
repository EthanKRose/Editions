#include "io/docx/docx_importer.h"

#include "core/model/validate.h"
#include "io/docx/docx_reading.h"
#include "io/docx/story_reader.h"
#include "io/docx/word_names.h"

#include <memory>
#include <new>
#include <utility>

namespace de {

namespace {

Error noDocument(const Part& part) {
    return {ErrorCode::InvalidArgument, "the text of the document is damaged", part.entry.name};
}

ImportResult readDocument(const std::shared_ptr<const OpcPackage>& package, const Limits& limits,
                          const CancelToken& cancel) {
    const Part& main = *package->mainPart(); // which a package that was read has
    DocxReading reading{*package, limits, cancel};
    ImportResult result;
    result.isTemplate = main.contentType.find("template") != std::string::npos;

    PartReading part(reading, main);
    const std::optional<XmlDocument> xml = reading.xmlOf(main, wordUri, {"document"});
    const XmlElement body = xml ? xml->root().child(wordUri, "body") : XmlElement();
    if (!body)
        throw ReadingStopped{noDocument(main)};
    const StoryId bodyId = reading.newStory();
    reading.stories.push_back(std::make_shared<const Story>(
        Story{bodyId, StoryKind::Body, StoryReader(part, StoryKind::Body).read(body), main.entry.name}));

    Document& document = result.document;
    document.stories = std::make_shared<const StoryMap>(std::move(reading.stories));
    document.anchors = std::make_shared<const AnchorTable>(std::move(reading.anchors));
    document.original = package;
    result.report = std::move(reading.report);
    result.isPartial = reading.isPartial;
    return result;
}

} // namespace

Result<ImportResult> DocxImporter::read(ByteSource& source, const Limits& limits, const CancelToken& cancel) {
    try {
        auto package = OpcPackage::read(source, limits, cancel);
        if (!package)
            return package.error();
        ImportResult result =
            readDocument(std::make_shared<const OpcPackage>(std::move(package).value()), limits, cancel);
        // Whatever the file, nobody gets a document that breaks the rules of the model.
        const std::vector<Violation> violations = validate(result.document);
        if (!violations.empty())
            return Error{ErrorCode::InvalidArgument, "the document cannot be read",
                         violations.front().message};
        return result;
    } catch (const ReadingStopped& stopped) {
        return stopped.error;
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "open a document"};
    }
}

} // namespace de

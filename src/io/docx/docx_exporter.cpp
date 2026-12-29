#include "io/docx/docx_exporter.h"

#include "io/docx/side_parts.h"
#include "io/docx/story_writer.h"

#include <exception>
#include <new>
#include <utility>

namespace de {

namespace {

constexpr std::string_view documentRelationship =
    "http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument";

LossReport writeDocument(const Document& document, const ExportContext& context, ByteSink& sink,
                         const Limits& limits, const CancelToken& cancel) {
    DocxWriting writing(document, context, limits, cancel);
    removeSignatures(writing);
    useNoteIds(writing);

    PartWriting main(writing, writing.mainName());
    writing.writeRoot(main.out, "w:document");
    PropDraft around(writing.props, "document", &placeIn<&documentRules>);
    writing.props.fill<DocSettings, &documentRules>(around, *document.settings);
    around.writeAttributes(main.out);
    around.writeChildren(main.out, [&](const OpaqueXml& kept) { return main.xmlOf(kept); });
    main.out.start("w:body");
    StoryWriter body(main);
    body.write(document.stories->body()->blocks);
    body.writeSection(document.finalSection);
    main.out.end();
    main.out.end();

    writeHeaders(writing);
    const bool hasNewSeparators = writeNotes(main);
    writeComments(main);
    removeEndnotes(writing);
    writeStyles(main);
    writeNumbering(main);
    writeSettings(main, hasNewSeparators);
    main.finish(wordType("document.main")); // also if it was a template
    if (writing.isNew)
        DocxWriting::check(writing.package.setRelationships(
            "", {{"rId1", std::string(documentRelationship), writing.mainName(), false}}));
    writeProperties(writing);
    removePeople(writing);
    removeUnused(writing);
    writing.checkStop();
    DocxWriting::check(writing.package.checkSize(limits));
    DocxWriting::check(writing.package.write(sink, cancel));
    return std::move(writing.report);
}

} // namespace

Result<LossReport> DocxExporter::write(const Document& document, const ExportContext& context, ByteSink& sink,
                                       const CancelToken& cancel) {
    try {
        return writeDocument(document, context, sink, limits_, cancel);
    } catch (const ReadingStopped& stopped) {
        return stopped.error;
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "write a document"};
    } catch (const std::exception& other) { // such as one of the sink
        return Error{ErrorCode::InvalidArgument, other.what(), "write a document"};
    }
}

} // namespace de

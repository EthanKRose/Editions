#include "io/rtf/rtf_importer.h"

#include "core/model/validate.h"
#include "io/rtf/rtf_reading.h"

#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

bool isRtf(std::string_view file) { return file.starts_with("{\\rtf"); }

std::string_view textOf(const std::vector<std::byte>& bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

struct ReadRtf {
    ImportResult result;
    bool endsOpen = false;
};

ReadRtf readFile(ByteSource& source, const Document& blank, bool isPiece, const Limits& limits,
                 const CancelToken& cancel) {
    const auto bytes = readAll(source, limits.rtfFile, cancel);
    if (!bytes)
        throw RtfStopped{bytes.error()};
    if (!isRtf(textOf(bytes.value())))
        throw RtfStopped{{ErrorCode::InvalidArgument, "this is no RTF file", {}}};

    ReadRtf done;
    Document& document = done.result.document;
    RtfReading reading(textOf(bytes.value()), blank, isPiece, limits, cancel, done.result);
    reading.read();
    done.endsOpen = reading.endsOpen();

    std::vector<Block> blocks = reading.takeBlocks();
    if (isPiece && !reading.blocks.hasAnything())
        return done; // nothing to paste
    if (blocks.empty() || (!isPiece && !std::holds_alternative<Ref<Paragraph>>(blocks.back()))) {
        Paragraph last;
        last.id = reading.blocks.newId();
        blocks.emplace_back(std::make_shared<const Paragraph>(std::move(last)));
    }
    document = blank;
    document.id = newDocumentId();
    reading.definitions.giveTo(document);
    Story body;
    body.id = {1};
    body.blocks = BlockList(blocks);
    document.stories =
        std::make_shared<const StoryMap>(StoryMap({std::make_shared<const Story>(std::move(body))}));
    document.anchors = emptyOf<AnchorTable>();
    document.comments = emptyOf<CommentTable>();
    document.original = nullptr;
    if (isPiece)
        return done;
    SectionProps page = *blank.finalSection;
    for (const auto field :
         {&SectionProps::pageWidth, &SectionProps::pageHeight, &SectionProps::marginTop,
          &SectionProps::marginBottom, &SectionProps::marginLeft, &SectionProps::marginRight,
          &SectionProps::marginHeader, &SectionProps::marginFooter, &SectionProps::gutter})
        if (reading.pageSaid.*field)
            page.*field = reading.pageSaid.*field;
    if (reading.pageSaid.landscape)
        page.landscape = true;
    document.finalSection = std::make_shared<const SectionProps>(std::move(page));
    if (reading.tabDistance) {
        DocSettings settings = *blank.settings;
        settings.defaultTabStop = *reading.tabDistance;
        document.settings = std::make_shared<const DocSettings>(std::move(settings));
    }
    return done;
}

} // namespace

Result<ImportResult> RtfImporter::read(ByteSource& source, const Limits& limits, const CancelToken& cancel) {
    try {
        ReadRtf done = readFile(source, blank_, false, limits, cancel);
        // Whatever the file, nobody gets a document that breaks the rules of the model.
        if (const std::vector<Violation> violations = validate(done.result.document); !violations.empty())
            return Error{ErrorCode::InvalidArgument, "the file cannot be read as a document",
                         violations.front().message};
        return std::move(done.result);
    } catch (const RtfStopped& stopped) {
        return stopped.error;
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "open an RTF file"};
    }
}

Result<RtfPiece> readRtfSlice(ByteSource& source, const Document& target, const Limits& limits,
                              const CancelToken& cancel) {
    try {
        ReadRtf done = readFile(source, target, true, limits, cancel); // with an empty document for nothing
        RtfPiece result;
        result.slice.content = std::move(done.result.document);
        result.slice.openEnd = done.endsOpen;
        result.report = std::move(done.result.report);
        return result;
    } catch (const RtfStopped& stopped) {
        return stopped.error;
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "paste"};
    }
}

} // namespace de

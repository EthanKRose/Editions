#include "io/base/unicode.h"
#include "io/docx/story_writer.h"
#include "io/docx/unknown_content.h"

#include <algorithm>
#include <array>
#include <set>
#include <utility>

namespace de {

namespace {

constexpr std::string_view mathUri = "http://schemas.openxmlformats.org/officeDocument/2006/math";

// Whether kept content stands beside runs and not in one. By the schema (EG_RunInnerContent); what other
// namespaces have is put into a run.
bool isBesideRuns(const XmlElement& element) {
    static constexpr std::array<std::string_view, 31> inRuns{"br",
                                                             "t",
                                                             "contentPart",
                                                             "delText",
                                                             "instrText",
                                                             "delInstrText",
                                                             "noBreakHyphen",
                                                             "softHyphen",
                                                             "dayShort",
                                                             "monthShort",
                                                             "yearShort",
                                                             "dayLong",
                                                             "monthLong",
                                                             "yearLong",
                                                             "annotationRef",
                                                             "footnoteRef",
                                                             "endnoteRef",
                                                             "separator",
                                                             "continuationSeparator",
                                                             "sym",
                                                             "pgNum",
                                                             "cr",
                                                             "tab",
                                                             "object",
                                                             "pict",
                                                             "fldChar",
                                                             "ruby",
                                                             "footnoteReference",
                                                             "endnoteReference",
                                                             "drawing",
                                                             "ptab"};
    if (element.namespaceUri() == mathUri)
        return true;
    if (element.is(compatibilityNamespace, "AlternateContent")) {
        for (XmlElement choice = element.firstChild(); choice; choice = choice.next())
            if (const XmlElement first = choice.firstChild())
                return isBesideRuns(first);
        return false;
    }
    return element.namespaceUri() == wordUri && element.localName() != "commentReference" &&
           std::ranges::find(inRuns, element.localName()) == inRuns.end();
}

} // namespace

void StoryWriter::writeParagraph(const Paragraph& paragraph, const Block* next) {
    out_.start("w:p");
    if (paragraph.id == named_.first && !named_.second.empty())
        out_.attribute("w14:paraId", named_.second);
    writeLook(paragraph);
    if (!ownMark_.empty()) {
        out_.start("w:r");
        out_.start(std::exchange(ownMark_, {}));
        out_.end();
        out_.end();
    }
    for (const FieldSpec* const each : std::exchange(begins_, {})) {
        writeFieldChar("begin", {}, each);
        writeCode(*each, {});
        writeFieldChar("separate", {});
    }
    writeContent({paragraph.text, paragraph.runs, paragraph.objects, paragraph.id});
    closeMarks();
    if (const auto ends = ends_.find(paragraph.id); ends != ends_.end()) {
        if (paragraph.text.empty()) { // or a reader takes the paragraph for one that only ends the field
            openRun({});
            out_.start("w:t");
            out_.end();
        }
        for (; ends->second > 0; --ends->second)
            writeFieldChar("end", {});
        closeRun();
    }
    const RevisionMarks* const marks = paragraph.mark.marks.get();
    setMove(false, marks != nullptr ? marks->inserted : std::nullopt);
    setMove(true, marks != nullptr ? marks->deleted : std::nullopt);
    out_.end();
    endMoves(next);
}

void StoryWriter::writeLook(const Paragraph& paragraph) {
    const ParagraphMark& mark = paragraph.mark;
    part_.writeProps<ParagraphProps, &paragraphRules>(
        "pPr", paragraph.props, paragraph.propsChange, [] {},
        [&] {
            part_.writeProps<RunProps, &runRules>(
                "rPr", mark.props, mark.marks ? mark.marks->formatted : nullptr,
                [&] {
                    if (!mark.marks)
                        return;
                    // In the order of EG_ParaRPrTrackChanges: ins, del, moveFrom, moveTo.
                    const bool isTo = moveOf(mark.marks->inserted).has_value();
                    const bool isFrom = moveOf(mark.marks->deleted).has_value();
                    const auto one = [](const std::optional<ChangeMark>& inserted,
                                        const std::optional<ChangeMark>& deleted) {
                        return std::make_shared<const RevisionMarks>(RevisionMarks{inserted, deleted, {}});
                    };
                    writeMarks(one(isTo ? std::nullopt : mark.marks->inserted,
                                   isFrom ? std::nullopt : mark.marks->deleted),
                               "w:ins", "w:del");
                    writeMarks(one({}, isFrom ? mark.marks->deleted : std::nullopt), "", "w:moveFrom");
                    writeMarks(one(isTo ? mark.marks->inserted : std::nullopt, {}), "w:moveTo", "");
                },
                [] {});
            if (mark.sectionBreak)
                writeSection(mark.sectionBreak);
        });
}

void StoryWriter::writeSection(const Ref<SectionProps>& section) {
    struct Reference {
        std::optional<StoryId> SectionProps::* story;
        std::string_view kind, type;
    };
    static constexpr std::array references{Reference{&SectionProps::headerDefault, "header", "default"},
                                           Reference{&SectionProps::headerFirst, "header", "first"},
                                           Reference{&SectionProps::headerEven, "header", "even"},
                                           Reference{&SectionProps::footerDefault, "footer", "default"},
                                           Reference{&SectionProps::footerFirst, "footer", "first"},
                                           Reference{&SectionProps::footerEven, "footer", "even"}};
    part_.writeProps<SectionProps, &sectionRules>(
        "sectPr", section, section->propsChange,
        [&] {
            for (const Reference& each : references) {
                const std::optional<StoryId>& id = (*section).*each.story;
                const Ref<Story> story = id ? document_.document.stories->find(*id) : nullptr;
                if (!story)
                    continue;
                out_.start("w:" + std::string(each.kind) + "Reference");
                out_.attribute("w:type", each.type);
                out_.attribute(
                    "r:id", part_.relationshipTo(std::string(relationshipUri) + "/" + std::string(each.kind),
                                                 document_.partOf(*story), false));
                out_.end();
            }
        },
        [] {}, true);
}

// ---- What is around the text ----

// Links and controls, the outer ones first. None of them cross: a link is written in pieces for that.
std::vector<StoryWriter::Container> StoryWriter::containersOf(const Content& content) const {
    std::vector<Container> result;
    if (content.block != BlockId{})
        for (const std::size_t each : document_.anchorsIn(content.block).controls) {
            const Anchor& anchor = document_.document.anchors->anchors()[each];
            result.push_back({anchor.start.offset, anchor.end.offset, each, nullptr, each});
        }
    const std::size_t controls = result.size();
    std::uint32_t at = 0;
    for (std::size_t i = 0; i < content.runs.size(); ++i) {
        const Ref<Link>& link = content.runs[i].link;
        const bool goesOn = i + 1 < content.runs.size() && content.runs[i + 1].link == link;
        if (goesOn && link)
            continue;
        const std::uint32_t end = content.runs[i].end;
        for (std::uint32_t start = at; link && start < end;) {
            std::uint32_t stop = end;
            for (std::size_t j = 0; j < controls; ++j) {
                const Container& other = result[j];
                if (other.start < start && other.end > start && other.end < stop)
                    stop = other.end; // it starts before this and ends in it
                else if (other.start > start && other.start < stop && other.end > stop)
                    stop = other.start;
            }
            result.push_back({start, stop, SIZE_MAX, link.get(), 0});
            start = stop;
        }
        at = end;
    }
    std::ranges::sort(result, [](const Container& a, const Container& b) {
        return a.start != b.start ? a.start < b.start : a.end != b.end ? a.end > b.end : a.order < b.order;
    });
    return result;
}

void StoryWriter::openContainer(const Container& container) {
    closeMarks();
    if (container.link == nullptr) {
        part_.startShell(*document_.document.anchors->payload(container.anchor)->xml);
        return;
    }
    const Link& link = *container.link;
    out_.start("w:hyperlink");
    if (!link.url.empty())
        out_.attribute("r:id", part_.relationshipTo(std::string(relationshipUri) + "/hyperlink",
                                                    toUtf8(link.url), true));
    if (!link.anchor.empty())
        out_.attribute("w:anchor", link.anchor);
    if (!link.tooltip.empty())
        out_.attribute("w:tooltip", link.tooltip);
    for (const UnknownAttribute& each : link.unknown.attributes)
        writeKeptAttribute(out_, each.name, each.namespaceUri, each.value);
}

void StoryWriter::closeContainer(const Container& container) {
    closeMarks();
    if (container.link == nullptr)
        part_.endShell();
    else
        out_.end();
}

void StoryWriter::writeRangeEnd(const DocxWriting::AnchorEnd& end) {
    closeMarks();
    const Anchor& anchor = document_.document.anchors->anchors()[end.anchor];
    const AnchorPayload& payload = *document_.document.anchors->payload(end.anchor);
    const auto marker = [&](std::string_view name, const std::string& id) {
        out_.start(name);
        out_.attribute("w:id", id);
    };
    if (anchor.kind == AnchorKind::OpaqueRange) {
        if (end.isStart)
            part_.raw(*payload.xml);
        else if (!payload.unknown.elements.empty())
            part_.raw(payload.unknown.elements.front());
    } else if (anchor.kind == AnchorKind::Bookmark) {
        marker(end.isStart ? "w:bookmarkStart" : "w:bookmarkEnd", document_.idOf(end.anchor));
        if (end.isStart)
            out_.attribute("w:name", payload.name);
        for (const UnknownAttribute& each : payload.unknown.attributes)
            if (each.element.empty() == end.isStart)
                writeKeptAttribute(out_, each.name, each.namespaceUri, each.value);
        out_.end();
    } else {
        // As Word writes them, replies too: each end with its reference.
        for (const Comment* const each : document_.threadOf(payload.comment)) {
            marker(end.isStart ? "w:commentRangeStart" : "w:commentRangeEnd", document_.idOf(*each));
            out_.end();
            if (end.isStart)
                continue;
            out_.start("w:r");
            marker("w:commentReference", document_.idOf(*each));
            out_.end();
            out_.end();
        }
    }
}

// ---- The text ----

void StoryWriter::writeContent(const Content& content) {
    const std::vector<Container> containers = containersOf(content);
    const auto& ends = document_.anchorsIn(content.block).ends; // none for a result, which has no block
    std::set<std::uint32_t> cuts{0, static_cast<std::uint32_t>(content.text.size())};
    for (const Container& each : containers)
        cuts.insert({each.start, each.end});
    for (const DocxWriting::AnchorEnd& each : ends)
        cuts.insert(each.offset);
    for (const Run& run : content.runs)
        cuts.insert(run.end);

    std::vector<const Container*> open;
    std::size_t next = 0, run = 0, object = 0;
    std::size_t end = 0;
    for (auto cut = cuts.begin(); cut != cuts.end(); ++cut) {
        const std::uint32_t at = *cut;
        for (; !open.empty() && open.back()->end <= at; open.pop_back())
            closeContainer(*open.back());
        for (; end < ends.size() && ends[end].offset <= at; ++end)
            writeRangeEnd(ends[end]);
        // Controls without content are next to those around content, or in them if they were read later.
        std::vector<const Container*> empty;
        std::vector<const Container*> starting;
        for (; next < containers.size() && containers[next].start <= at; ++next)
            (containers[next].end == at ? empty : starting).push_back(&containers[next]);
        auto waiting = empty.begin();
        for (const Container* const each : starting) {
            for (; waiting != empty.end() && (*waiting)->order < each->order; ++waiting) {
                openContainer(**waiting);
                closeContainer(**waiting);
            }
            openContainer(*each);
            open.push_back(each);
        }
        for (; waiting != empty.end(); ++waiting) {
            openContainer(**waiting);
            closeContainer(**waiting);
        }
        const auto after = std::next(cut);
        if (after == cuts.end())
            break;
        while (run < content.runs.size() && content.runs[run].end <= at)
            ++run;
        writePiece(content, content.runs[run], at, *after, object);
        object += static_cast<std::size_t>(
            std::ranges::count(std::u16string_view(content.text).substr(at, *after - at), objectCharacter));
    }
}

void StoryWriter::writePiece(const Content& content, const Run& run, std::uint32_t from, std::uint32_t to,
                             std::size_t object) {
    const Ref<RevisionMarks>& marks = content.marks != nullptr ? *content.marks : run.marks;
    setMarks(marks ? marks->inserted : std::nullopt, marks ? marks->deleted : std::nullopt);
    std::u16string_view rest = std::u16string_view(content.text).substr(from, to - from);
    while (!rest.empty()) {
        if (rest.front() != objectCharacter) {
            const std::size_t size = std::min(rest.find(objectCharacter), rest.size());
            if (!isRunOpen_)
                openRun(run);
            writeText(rest.substr(0, size));
            rest.remove_prefix(size);
            continue;
        }
        const InlineObject& held = content.objects[object++];
        // Others take the text beside a note for its own mark, for example. Only a break is like a character.
        const bool isBreak = std::holds_alternative<Ref<Break>>(held);
        if (!isBreak)
            closeRun();
        if (!isRunOpen_)
            openRun(run);
        writeObject(content, run, held, to - static_cast<std::uint32_t>(rest.size()));
        if (!isBreak)
            closeRun();
        rest.remove_prefix(1);
    }
    closeRun();
}

void StoryWriter::openRun(const Run& run) {
    out_.start("w:r");
    isRunOpen_ = true;
    part_.writeProps<RunProps, &runRules>(
        "rPr", run.props, run.marks ? run.marks->formatted : nullptr, [] {}, [] {});
}

void StoryWriter::closeRun() {
    if (std::exchange(isRunOpen_, false))
        out_.endOrDrop();
}

void StoryWriter::writeText(std::u16string_view text) {
    struct Special {
        char16_t character;
        std::string_view element;
    };
    static constexpr std::array specials{Special{u'\t', "w:tab"}, Special{u'\n', "w:br"},
                                         Special{u'\u2011', "w:noBreakHyphen"},
                                         Special{u'\u00AD', "w:softHyphen"}};
    const bool isDeleted = deleted_ && !moveOf(deleted_);
    while (!text.empty()) {
        const std::size_t size = std::min(text.find_first_of(u"\t\n\u2011\u00AD"), text.size());
        if (size != 0) {
            out_.start(isDeleted ? "w:delText" : "w:t");
            if (text.front() == u' ' || text[size - 1] == u' ')
                out_.attribute("xml:space", std::string_view("preserve"));
            out_.text(text.substr(0, size));
            out_.end();
        } else {
            out_.start(std::ranges::find(specials, text.front(), &Special::character)->element);
            out_.end();
        }
        text.remove_prefix(std::max<std::size_t>(size, 1));
    }
}

void StoryWriter::writeObject(const Content& content, const Run& run, const InlineObject& object,
                              std::uint32_t at) {
    if (const auto* image = std::get_if<Ref<Image>>(&object)) {
        writePicture(part_, **image);
    } else if (const auto* field = std::get_if<Ref<Field>>(&object)) {
        writeField(content, run, **field, at);
    } else if (const auto* note = std::get_if<Ref<NoteRef>>(&object)) {
        out_.start("w:footnoteReference");
        if ((*note)->customMark)
            out_.attribute("w:customMarkFollows", std::string_view("1"));
        out_.attribute("w:id", document_.idOfNote(**note));
        out_.end();
    } else if (const auto* pause = std::get_if<Ref<Break>>(&object)) {
        out_.start("w:br");
        out_.attribute("w:type", std::string_view((*pause)->kind == BreakKind::Page ? "page" : "column"));
        out_.end();
    } else {
        const OpaqueXml& kept = *std::get<Ref<OpaqueInline>>(object)->xml;
        const std::string text = part_.xmlOf(kept);
        const auto xml = XmlDocument::parseFragment(text, kept.namespaces, Limits(), document_.cancel);
        document_.checkStop();
        if (!xml) {
            document_.add(LossSeverity::Lost, LossCode::UnknownElement, kept.xml);
            return;
        }
        const XmlElement root = xml.value().root();
        const bool areRuns = root.is(wordUri, "p"); // several, kept together: see opaqueOfRuns()
        if (!areRuns && !isBesideRuns(root)) {
            out_.raw(text, kept.namespaces);
            return;
        }
        closeRun();
        if (!areRuns)
            out_.raw(text, kept.namespaces);
        else
            for (const XmlElement& each : childrenOf(root))
                out_.raw(each.xml(), each.namespaces());
    }
}

// ---- Fields ----

void StoryWriter::writeFieldChar(std::string_view type, const Run& run, const FieldSpec* spec) {
    if (!isRunOpen_)
        openRun(run);
    out_.start("w:fldChar");
    out_.attribute("w:fldCharType", type);
    if (spec != nullptr) {
        if (spec->locked)
            out_.attribute("w:fldLock", std::string_view("1"));
        for (const UnknownAttribute& each : spec->unknown.attributes)
            writeKeptAttribute(out_, each.name, each.namespaceUri, each.value);
        for (const OpaqueXml& each : spec->unknown.elements)
            part_.raw(each);
    }
    out_.end();
    closeRun();
}

void StoryWriter::writeCode(const FieldSpec& spec, const Run& run) {
    openRun(run);
    out_.start(deleted_ && !moveOf(deleted_) ? "w:delInstrText" : "w:instrText");
    out_.attribute("xml:space", std::string_view("preserve"));
    out_.text(spec.instruction);
    out_.end();
    closeRun();
}

void StoryWriter::writeField(const Content& content, const Run& run, const Field& field, std::uint32_t at) {
    // What it shows now, where that is another text than in the file.
    const FieldValue* const value =
        content.block == BlockId{} ? nullptr : document_.context.fields.find(content.block, at);
    InlineSlice shown;
    const bool isOther = value != nullptr && !value->missingTarget && value->text != field.cached.text;
    if (isOther && !value->text.empty()) {
        Run look = field.cached.runs.empty() ? Run{0, run.props, {}, {}} : field.cached.runs.front();
        look.end = static_cast<std::uint32_t>(value->text.size());
        look.link = nullptr;
        shown = {value->text, {look}, {}};
    }
    const InlineSlice& result = isOther ? shown : field.cached;
    const Ref<RevisionMarks>& marks = content.marks != nullptr ? *content.marks : run.marks;
    writeFieldChar("begin", run, &field.spec);
    writeCode(field.spec, run);
    writeFieldChar("separate", run);
    writeContent({result.text, result.runs, result.objects, {}, &marks});
    setMarks(marks ? marks->inserted : std::nullopt, marks ? marks->deleted : std::nullopt);
    writeFieldChar("end", run);
}

} // namespace de

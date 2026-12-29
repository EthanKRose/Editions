#include "io/base/unicode.h"
#include "io/docx/range_markers.h"
#include "io/docx/revision_reader.h"
#include "io/docx/story_writer.h"
#include "io/docx/unknown_content.h"

#include <algorithm>
#include <array>
#include <set>
#include <utility>

namespace de {

void StoryWriter::writeParagraph(const Paragraph& paragraph, const Block* next) {
    out_.start("w:p");
    if (paragraph.id == named_.first && !named_.second.empty())
        out_.attribute("w14:paraId", named_.second);
    writeLook(paragraph);
    if (!ownMark_.empty()) {
        openRun({0, ownLook_, {}, {}});
        out_.start(std::exchange(ownMark_, {}));
        out_.end();
        closeRun();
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
    const auto isOutside = [](const Container& a, const Container& b) {
        return a.start != b.start ? a.start < b.start : a.end != b.end ? a.end > b.end : a.order < b.order;
    };
    std::ranges::sort(result, isOutside);
    const std::vector<Container> controls = result;
    // The ends of the controls that start before a link, the inner ones last, and the first one that does
    // not.
    std::vector<std::uint32_t> around;
    std::size_t next = 0;
    std::uint32_t at = 0;
    for (std::size_t i = 0; i < content.runs.size(); ++i) {
        const Ref<Link>& link = content.runs[i].link;
        const bool goesOn = i + 1 < content.runs.size() && content.runs[i + 1].link == link;
        if (goesOn && link)
            continue;
        const std::uint32_t end = content.runs[i].end;
        for (std::uint32_t start = at; link && start < end;) {
            for (; next < controls.size() && controls[next].start < start; ++next) {
                while (!around.empty() && around.back() <= controls[next].start)
                    around.pop_back();
                around.push_back(controls[next].end);
            }
            while (!around.empty() && around.back() <= start)
                around.pop_back();
            std::uint32_t stop = around.empty() ? end : std::min(end, around.back());
            // Up to one that starts in the link and ends behind it.
            for (std::size_t j = next; j < controls.size() && controls[j].start < stop; ++j)
                if (controls[j].start > start && controls[j].end > stop)
                    stop = controls[j].start;
            result.push_back({start, stop, SIZE_MAX, link.get(), 0});
            start = stop;
        }
        at = end;
    }
    std::ranges::sort(result, isOutside);
    return result;
}

void StoryWriter::openContainer(const Container& container) {
    closeMarks();
    if (container.link == nullptr) {
        part_.startShell(*document_.document.anchors->payload(container.anchor)->xml);
        return;
    }
    const Link& link = *container.link;
    if (!link.url.empty() && !part_.hasRoomForLink(toUtf8(link.url))) {
        linkFields_.push_back(&link);
        FieldSpec spec;
        spec.instruction = codeOf(link);
        writeFieldChar("begin", {});
        writeCode(spec, {});
        writeFieldChar("separate", {});
        return;
    }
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
    if (container.link == nullptr) {
        part_.endShell();
    } else if (!linkFields_.empty() && linkFields_.back() == container.link) {
        linkFields_.pop_back();
        writeFieldChar("end", {});
    } else {
        out_.end();
    }
}

std::u16string StoryWriter::codeOf(const Link& link) {
    std::u16string code = u" HYPERLINK";
    const auto add = [&](std::u16string_view name, std::u16string_view value) {
        code.append(name).append(u" \"");
        for (const char16_t each : value)
            (each == u'"' || each == u'\\' ? code += u'\\' : code) += each;
        code += u'"';
    };
    add(u"", link.url);
    if (!link.anchor.empty())
        add(u" \\l", link.anchor);
    if (!link.tooltip.empty())
        add(u" \\o", link.tooltip);
    for (const UnknownAttribute& each : link.unknown.attributes)
        if (each.name == "w:tgtFrame")
            add(u" \\t", toUtf16(each.value));
        else
            document_.add(LossSeverity::Lost, LossCode::UnknownElement, "w:hyperlink " + each.name);
    return code += u' ';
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
            const std::u16string_view text = rest.substr(0, size);
            // Nothing puts others into such a run. They would be no signs.
            const bool isOfSigns = run.props->symbolFont && std::ranges::none_of(text, [](char16_t c) {
                                       return c < 0x20 || (c >= 0xD800 && c <= 0xDFFF);
                                   });
            if (isOfSigns)
                writeSigns(text, *run.props->symbolFont);
            else
                writeText(text);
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

void StoryWriter::writeSigns(std::u16string_view text, const std::u16string& font) {
    constexpr std::string_view digits = "0123456789ABCDEF";
    for (const char16_t sign : text) {
        std::string code;
        for (int shift = 12; shift >= 0; shift -= 4)
            code += digits[(static_cast<unsigned>(sign) >> static_cast<unsigned>(shift)) & 15U];
        out_.start("w:sym");
        out_.attribute("w:font", font);
        out_.attribute("w:char", std::string_view(code));
        out_.end();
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
        out_.attribute("w:id", document_.idOfNote((*note)->story));
        out_.end();
    } else if (const auto* pause = std::get_if<Ref<Break>>(&object)) {
        out_.start("w:br");
        out_.attribute("w:type", std::string_view((*pause)->kind == BreakKind::Page ? "page" : "column"));
        out_.end();
    } else {
        const OpaqueInline& opaque = *std::get<Ref<OpaqueInline>>(object);
        const OpaqueXml& kept = *opaque.xml;
        const std::string text = part_.xmlOf(kept);
        const auto xml = XmlDocument::parseFragment(text, kept.namespaces, Limits(), document_.cancel);
        document_.checkStop();
        if (!xml) {
            document_.add(LossSeverity::Lost, LossCode::UnknownElement, kept.xml);
            return;
        }
        const XmlElement root = xml.value().root();
        const bool areRuns = root.is(wordUri, keptRuns);
        // Kept where the importer understands it elsewhere, such as text beside runs or a run in one: it
        // stood in a wrong place. There it stays, or it would become content of the document.
        const bool isStray = opaque.role == MarkerRole::None &&
                             (root.is(wordUri, "r") || root.is(wordUri, "pPr") ||
                              root.is(wordUri, "hyperlink") || isChange(root) || MoveRanges::isMarker(root) ||
                              RangeMarkers::isMarker(root) || isWrapper(root, true));
        if (!areRuns && (isStray || !isBesideRuns(root))) {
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
    const FieldValue* value = nullptr;
    if (content.block != BlockId{}) {
        const auto& pages = document_.context.pageValues;
        const auto ofPage = pages.find({content.block, at});
        value = ofPage != pages.end() ? &ofPage->second : document_.context.fields.find(content.block, at);
    }
    InlineSlice shown;
    std::u16string saved = field.cached.text;
    std::erase(saved, objectCharacter); // a value has only text, and its pictures and breaks are no change
    const bool isOther = value != nullptr && !value->missingTarget && value->text != saved;
    if (isOther && !value->text.empty()) {
        Run look = field.cached.runs.empty() ? Run{0, run.props, {}, {}} : field.cached.runs.front();
        look.end = static_cast<std::uint32_t>(value->text.size());
        look.link = nullptr;
        shown = {value->text, {look}, {}};
    }
    if (isOther && std::ranges::any_of(field.cached.objects, [](const InlineObject& each) {
            return !std::holds_alternative<Ref<Break>>(each);
        }))
        document_.add(LossSeverity::Lost, LossCode::UnknownElement, "w:drawing");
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

#include "io/docx/docx_summary.h"

#include "io/docx/field_code.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace de {

namespace {

// None of them is legal text.
constexpr char16_t rowSign = u'\u0001', cellSign = u'\u0002', blockSign = u'\u0003', noteSign = u'\u0004',
                   paragraphSign = u'\u0005', objectSign = u'\u0006', commentSign = u'\u0007';

template <class Visit> void forEachParagraph(const BlockList& blocks, const Visit& visit) {
    for (const Block& block : blocks) {
        if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&block))
            visit(**paragraph);
        else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block))
            forEachParagraph((*wrapper)->children, visit);
        else if (const auto* contents = std::get_if<Ref<FieldBlock>>(&block))
            forEachParagraph((*contents)->children, visit);
        else if (const auto* table = std::get_if<Ref<Table>>(&block))
            for (const Ref<Row>& row : (*table)->rows)
                for (const Ref<Cell>& cell : row->cells)
                    forEachParagraph(cell->children, visit);
    }
}

// What is found once for the whole document, by the block where it starts.
struct Places {
    std::unordered_map<BlockId, std::vector<CommentId>> comments;
    // The results of w:fldSimple that are kept as they are. Such a field can be a Field in the file, once the
    // user has deleted what was special in it. That of a link is text in both. Where the writer cannot use
    // the element, its result is text in the file.
    std::unordered_map<BlockId, std::vector<std::pair<std::uint32_t, std::uint32_t>>> results;
};

bool isSimpleField(const OpaqueXml& shell) {
    if (shell.xml.find("fldSimple") == std::string::npos)
        return false;
    const auto xml = XmlDocument::parseFragment(shell.xml, shell.namespaces, Limits());
    if (!xml || !xml.value().root().is(wordUri, "fldSimple"))
        return false;
    return !linkOf(legalUtf16(xml.value().root().attribute(wordUri, "instr").value_or("")));
}

Places placesIn(const Document& document, bool isResultText) {
    Places result;
    std::unordered_set<CommentId> known; // the first range of a comment counts
    const auto anchors = document.anchors->anchors();
    for (std::size_t i = 0; i < anchors.size(); ++i) {
        const Anchor& anchor = anchors[i];
        const auto& payload = document.anchors->payload(i);
        if (anchor.kind == AnchorKind::CommentRange && known.insert(payload->comment).second)
            result.comments[anchor.start.block].push_back(payload->comment);
        else if (anchor.kind == AnchorKind::InlineWrapper && !isResultText && isSimpleField(*payload->xml))
            result.results[anchor.start.block].emplace_back(anchor.start.offset, anchor.end.offset);
    }
    for (auto& [block, all] : result.results)
        std::ranges::sort(all);
    return result;
}

// Of one story. A field that goes over paragraphs in one document can be in one paragraph in the other, or be
// a table of contents.
class Summary {
public:
    Summary(const BlockList& blocks, const Places& places) : places_(places) {
        findFields(blocks);
        add(blocks);
    }
    std::u16string text;
    std::vector<StoryId> notes;      // that it refers to
    std::vector<CommentId> comments; // on its text, in fields too

private:
    struct Pair {
        std::u16string code;
        bool isStarted = false, isWhole = false;
        // Known when it is whole. The text of a link stays when the field is read as one.
        bool isLink = false, isContents = false;
        std::size_t start = 0; // the paragraph where it begins
    };

    void findFields(const BlockList& blocks) {
        forEachParagraph(blocks, [this](const Paragraph& paragraph) {
            for (const InlineObject& object : paragraph.objects) {
                const auto* const marker = std::get_if<Ref<OpaqueInline>>(&object);
                if (marker == nullptr || (*marker)->role == MarkerRole::None)
                    continue;
                Pair& pair = pairs_[(*marker)->pair];
                pair.isStarted = pair.isStarted || (*marker)->role == MarkerRole::FieldBegin;
                pair.isWhole = pair.isStarted && (*marker)->role == MarkerRole::FieldEnd;
                if ((*marker)->role < MarkerRole::FieldSeparate)
                    pair.code += codeIn(*(*marker)->xml);
            }
        });
        for (auto& [id, pair] : pairs_) {
            pair.isLink = linkOf(pair.code).has_value();
            pair.isContents = specOf(pair.code).kind == FieldKind::Toc;
        }
    }

    static std::u16string codeIn(const OpaqueXml& marker) {
        std::string code;
        if (const auto xml = XmlDocument::parseFragment(marker.xml, marker.namespaces, Limits(), {}))
            forEachElement(xml.value().root(), [&](const XmlElement& each) {
                if (each.is(wordUri, "instrText") || each.is(wordUri, "delInstrText"))
                    code += each.text();
                return true;
            });
        return legalUtf16(code);
    }

    void add(const BlockList& blocks) {
        bool isBehindTable = false;
        for (const Block& block : blocks) {
            const auto* const table = std::get_if<Ref<Table>>(&block);
            if (table != nullptr && (*table)->rows.empty())
                continue; // it is not written
            if (table != nullptr && isBehindTable)
                addSign(paragraphSign); // the writer puts one between them
            isBehindTable = table != nullptr;
            if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&block)) {
                add(**paragraph);
            } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
                add((*wrapper)->children);
            } else if (table != nullptr) {
                for (const Ref<Row>& row : (*table)->rows) {
                    addSign(rowSign);
                    for (const Ref<Cell>& cell : row->cells) {
                        addSign(cellSign);
                        add(cell->children);
                    }
                }
                isBehindContents_ = false;
            } else if (std::holds_alternative<Ref<OpaqueBlock>>(block)) {
                addSign(blockSign);
                isBehindContents_ = false;
            } else {
                addSign(paragraphSign); // as if the field was in pieces: that of its first paragraph
                addComments((std::get<Ref<FieldBlock>>(block))->children);
                isBehindContents_ = true;
            }
        }
    }

    void addSign(char16_t sign) {
        if (open_.empty())
            text += sign;
    }

    void addComments(const BlockList& blocks) {
        forEachParagraph(blocks, [this](const Paragraph& paragraph) { addComments(paragraph); });
    }
    void addComments(const Paragraph& paragraph) {
        if (const auto here = places_.comments.find(paragraph.id); here != places_.comments.end())
            comments.insert(comments.end(), here->second.begin(), here->second.end());
    }

    void add(const Paragraph& paragraph) {
        ++paragraph_;
        addComments(paragraph);
        const bool isEmpty = paragraph.text.empty();
        if (!isEmpty || !isBehindContents_)
            addSign(paragraphSign);
        if (!isEmpty)
            isBehindContents_ = false;
        const auto results = places_.results.find(paragraph.id);
        std::size_t object = 0, result = 0;
        std::uint32_t resultEnd = 0; // of the simple field that the place is in
        for (std::uint32_t at = 0; at < paragraph.text.size(); ++at) {
            for (; results != places_.results.end() && result < results->second.size() &&
                   results->second[result].first <= at;
                 ++result)
                resultEnd = std::max(resultEnd, results->second[result].second);
            const char16_t unit = paragraph.text[at];
            const bool isHidden = at < resultEnd;
            if (unit != objectCharacter) {
                if (!isHidden)
                    addSign(unit);
                continue;
            }
            const InlineObject& held = paragraph.objects[object++];
            const auto* const kept = std::get_if<Ref<OpaqueInline>>(&held);
            if (kept != nullptr && (*kept)->role != MarkerRole::None)
                addMarker(**kept, at + 1 == paragraph.text.size());
            else if (!isHidden && open_.empty())
                addObject(held);
        }
    }

    void addObject(const InlineObject& held) {
        if (const auto* note = std::get_if<Ref<NoteRef>>(&held)) {
            text += noteSign;
            notes.push_back((*note)->story);
        } else if (const auto* kept = std::get_if<Ref<OpaqueInline>>(&held)) {
            // A whole field without a result can be one in pieces, or the other way around.
            if ((*kept)->xml->xml.find("fldChar") == std::string::npos)
                text += objectSign;
        } else if (std::holds_alternative<Ref<Image>>(held)) {
            text += objectSign;
        }
    }

    void addMarker(const OpaqueInline& marker, bool isLast) {
        Pair& pair = pairs_.at(marker.pair);
        if (!pair.isWhole || pair.isLink)
            return;
        if (marker.role == MarkerRole::FieldBegin) {
            open_.insert(marker.pair);
            pair.start = paragraph_;
        } else if (marker.role == MarkerRole::FieldEnd) {
            open_.erase(marker.pair);
        }
        isBehindContents_ = isLast && open_.empty() && (pair.isContents || pair.start != paragraph_);
    }

    const Places& places_;
    std::map<PairId, Pair> pairs_;
    std::set<PairId> open_;
    std::size_t paragraph_ = 0;     // counted
    bool isBehindContents_ = false; // or behind another field that goes over paragraphs
};

} // namespace

bool DocumentSummary::isIn(const DocumentSummary& file) const {
    return stories == file.stories && std::ranges::includes(file.placeless, placeless);
}

DocumentSummary summaryOf(const Document& document, bool isResultText) {
    const Places places = placesIn(document, isResultText);
    std::unordered_map<CommentId, std::vector<StoryId>> threads; // by the first comment
    for (const Comment& comment : document.comments->all())
        threads[comment.parent.value_or(comment.id)].push_back(comment.story);

    std::unordered_set<StoryId> known;
    // The story and those that it leads to.
    const auto addAll = [&](std::vector<StoryId> waiting, std::vector<std::u16string>& to) {
        const auto addStory = [&](StoryId id) { waiting.push_back(id); };
        while (!waiting.empty()) {
            const StoryId id = waiting.back();
            waiting.pop_back();
            const Ref<Story> story = known.insert(id).second ? document.stories->find(id) : nullptr;
            if (!story)
                continue;
            Summary summary(story->blocks, places);
            std::ranges::for_each(summary.notes, addStory);
            for (const CommentId comment : summary.comments)
                if (const auto thread = threads.find(comment); thread != threads.end()) {
                    summary.text.append(thread->second.size(), commentSign);
                    std::ranges::for_each(thread->second, addStory);
                }
            to.push_back(std::move(summary.text));
        }
    };

    std::vector<StoryId> headers;
    const auto addSection = [&](const SectionProps& section) {
        for (const auto& each : {section.headerDefault, section.headerFirst, section.headerEven,
                                 section.footerDefault, section.footerFirst, section.footerEven})
            if (each)
                headers.push_back(*each);
    };
    const Ref<Story> body = document.stories->body();
    addSection(*document.finalSection);
    forEachParagraph(body->blocks, [&](const Paragraph& paragraph) {
        if (paragraph.mark.sectionBreak)
            addSection(*paragraph.mark.sectionBreak);
    });

    DocumentSummary result;
    addAll({body->id}, result.stories); // the body itself comes first
    addAll(std::move(headers), result.stories);
    for (const Comment& comment : document.comments->all())
        if (comment.hadNoPlace && !comment.parent)
            addAll(threads.at(comment.id), result.placeless);
    std::ranges::sort(result.stories.begin() + 1, result.stories.end()); // their order can be another one
    std::ranges::sort(result.placeless);
    return result;
}

} // namespace de

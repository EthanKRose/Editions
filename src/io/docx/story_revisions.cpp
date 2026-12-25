#include "io/docx/property_rules.h"
#include "io/docx/revision_reader.h"
#include "io/docx/story_reader.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <memory>
#include <utility>

namespace de {

namespace {

bool isDeletion(std::string_view name) { return name == "del" || name == "moveFrom"; }

} // namespace

bool StoryReader::isChange(const XmlElement& element) {
    const std::string_view name = element.localName();
    return element.namespaceUri() == wordUri &&
           (name == "ins" || name == "del" || name == "moveFrom" || name == "moveTo");
}

ChangeMark StoryReader::readChangeMark(const XmlElement& element, bool isParagraphEnd) {
    ChangeMark result;
    result.info = isParagraphEnd ? readRevisionLeaf(element, part_) : readRevision(element, part_);
    if (element.localName().starts_with("move")) {
        const bool isFrom = isDeletion(element.localName());
        result.move = isParagraphEnd ? moves_.atParagraphEnd(isFrom) : moves_.current(isFrom);
        if (!result.move) // an ordinary insertion or deletion then
            document_.add(LossSeverity::Approximated, LossCode::Repaired, element.name());
    }
    return result;
}

void StoryReader::readChanged(const XmlElement& element, std::size_t depth) {
    checkDepth(depth + 1);
    std::optional<ChangeMark>& mark = isDeletion(element.localName()) ? deleted_ : inserted_;
    const std::optional<ChangeMark> outer = mark;
    if (outer) // the model has one of each kind
        document_.add(LossSeverity::Approximated, LossCode::Repeated, element.name());
    else
        mark = readChangeMark(element, false);
    for (const XmlElement& child : childrenOf(element))
        readInline(child, depth + 1);
    mark = outer;
}

Ref<RevisionMarks> StoryReader::readMarks(const XmlElement& owner, std::string_view inserted,
                                          std::string_view deleted) {
    RevisionMarks marks;
    const auto read = [&](std::optional<ChangeMark>& mark, std::string_view name) {
        if (const XmlElement change = owner ? owner.child(wordUri, name) : XmlElement())
            mark = ChangeMark{readRevisionLeaf(change, part_), {}};
    };
    read(marks.inserted, inserted);
    read(marks.deleted, deleted);
    if (!marks.inserted && !marks.deleted)
        return nullptr;
    return std::make_shared<const RevisionMarks>(std::move(marks));
}

Ref<RevisionMarks> StoryReader::readParagraphEnd(const XmlElement& paragraph) {
    const XmlElement props = paragraph.child(wordUri, "pPr");
    const XmlElement look = props ? props.child(wordUri, "rPr") : XmlElement();
    if (!look)
        return nullptr;
    RevisionMarks marks;
    marks.formatted = readChange(look, "rPrChange", part_, runRules());
    for (XmlElement child = look.firstChild(); child; child = child.next()) {
        if (!isChange(child))
            continue;
        std::optional<ChangeMark>& mark = isDeletion(child.localName()) ? marks.deleted : marks.inserted;
        if (!mark)
            mark = readChangeMark(child, true);
        else
            document_.add(LossSeverity::Approximated, LossCode::Repeated, child.name());
    }
    if (!marks.inserted && !marks.deleted && !marks.formatted)
        return nullptr;
    return std::make_shared<const RevisionMarks>(std::move(marks));
}

} // namespace de

#include "io/docx/notes_reader.h"

#include "io/docx/story_reader.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <memory>
#include <utility>

namespace de {

bool isSeparator(const XmlElement& note) {
    const std::string_view type = note.attribute(wordUri, "type").value_or("normal");
    return type == "separator" || type == "continuationSeparator" || type == "continuationNotice";
}

namespace {

// Whether a separator is only a line, or nothing.
bool isPlain(const XmlElement& separator) {
    for (const XmlElement& child : childrenOf(separator)) {
        const bool isHolder = child.is(wordUri, "p") || child.is(wordUri, "r");
        const bool isOther = !child.is(wordUri, "pPr") && !child.is(wordUri, "rPr") &&
                             !child.is(wordUri, "separator") && !child.is(wordUri, "continuationSeparator");
        if (isHolder ? !isPlain(child) : isOther && !isPassing(child))
            return false;
    }
    return true;
}

} // namespace

NotesReader::NotesReader(std::unique_ptr<OpenPart> part, DocxReading& document)
    : document_(document), part_(std::move(part)) {
    if (!part_)
        return;
    reportAttributes(part_->xml.root(), document);
    for (const XmlElement& child : childrenOf(part_->xml.root())) {
        if (!child.is(wordUri, "footnote")) {
            if (!isPassing(child))
                document.add(LossSeverity::Lost, LossCode::UnknownElement, child.name());
            continue;
        }
        if (isSeparator(child)) {
            if (!isPlain(child))
                document.add(LossSeverity::Preserved, LossCode::NotShown, "w:separator");
            continue;
        }
        reportAttributes(child, document, {"id", "type"});
        std::string id(child.attribute(wordUri, "id").value_or(""));
        if (byId_.emplace(id, notes_.size()).second)
            notes_.push_back({child, std::move(id), {}});
        else
            document.add(LossSeverity::Approximated, LossCode::Repeated, "w:footnote " + id);
    }
}

StoryId NotesReader::find(const XmlElement& reference) {
    const std::string id(reference.attribute(wordUri, "id").value_or(""));
    const auto [found, isMissing] = byId_.emplace(id, notes_.size());
    if (isMissing) {
        notes_.push_back({});
        document_.add(LossSeverity::Approximated, LossCode::MissingTarget,
                      std::string(reference.name()) + " " + id);
    }
    Note& note = notes_[found->second];
    if (note.story == StoryId{}) {
        note.story = document_.newStory();
        used_.push_back(found->second);
    }
    return note.story;
}

void NotesReader::readStories() {
    for (std::size_t i = 0; i < used_.size(); ++i) {
        const Note note = notes_[used_[i]];
        Story story{note.story, StoryKind::Footnote, {}, note.id};
        if (note.element) {
            StoryReader reader(part_->reading, StoryKind::Footnote);
            story.blocks = reader.read(note.element);
            story.numberLook = reader.numberLook();
            story.hasNumber = story.numberLook != nullptr;
        } else {
            Paragraph empty;
            empty.id = document_.newBlock();
            story.blocks = BlockList(std::vector<Block>{std::make_shared<const Paragraph>(std::move(empty))});
        }
        document_.stories.push_back(std::make_shared<const Story>(std::move(story)));
    }
    for (const Note& note : notes_) // one that only something kept refers to stays in the file
        if (note.story == StoryId{} && !document_.keptNotes.contains(note.id))
            document_.add(LossSeverity::Lost, LossCode::UnknownElement, "w:footnote " + note.id);
}

} // namespace de

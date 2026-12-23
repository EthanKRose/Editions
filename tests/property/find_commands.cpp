#include "core/commands/find.h"
#include "property/command_tools.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// Find and replace for the generator.
namespace de::test::property {

namespace {

// Letters that the documents have, one that folds to two, and a cluster.
TextQuery chooseQuery(const Choices& choices, std::size_t argument) {
    static const std::vector<std::u16string> texts{u"w",  u"word",   u"k",      u"o",       u" ",
                                                   u"kk", u"\u05DC", u"D",      u"e\u0301", u"words ",
                                                   u"wo", u"1",      u"\u00DF", u"dog"};
    TextQuery result;
    result.text = texts.at(choices.pick(argument, texts.size()));
    result.matchCase = choices.pick(argument, 3) == 2;
    result.wholeWords = choices.pick(argument, 4) == 3;
    return result;
}

std::size_t objectsIn(const Document& document) {
    std::size_t result = 0;
    for (const StoryText& text : storyTexts(document))
        for (const Paragraph* paragraph : text.paragraphs)
            result += paragraph->objects.size();
    return result;
}

// Fails if an anchor went that had more than a part of a match, or all of one.
void checkAnchors(Session& session, const Document& before, const std::vector<TextMatch>& matches) {
    for (const Anchor& anchor : before.anchors->anchors()) {
        if (session.editor.document().anchors->find(anchor.id))
            continue;
        const bool isPart = std::ranges::any_of(matches, [&anchor](const TextMatch& match) {
            return anchor.start.block == match.from.block && anchor.end.block == match.to.block &&
                   match.from.offset <= anchor.start.offset && anchor.end.offset <= match.to.offset &&
                   (match.from != anchor.start || match.to != anchor.end);
        });
        if (!isPart)
            session.fail("the anchor " + std::to_string(anchor.id.value) + " is lost");
    }
}

void replaceEverywhere(Session& session, const Choices& choices) {
    const TextQuery query = chooseQuery(choices, 0);
    static const std::vector<std::u16string> texts{u"\u2603", u"kk", u"", u"\u2603 \u2603", u"Word"};
    const std::u16string& text = texts.at(choices.pick(1, texts.size()));
    if (sizeOf(session.editor.document()) > largestDocument) {
        session.note("too large");
        return;
    }
    const Document before = session.editor.document();
    std::vector<TextMatch> matches = findAll(before, query);
    std::erase_if(matches, [](const TextMatch& match) { return !match.isReplaceable; });
    std::string note = std::to_string(matches.size()) + " matches of";
    for (const char16_t unit : query.text)
        note += " " + std::to_string(static_cast<unsigned>(unit));
    note += std::string(query.matchCase ? ", cased" : "") + (query.wholeWords ? ", words" : "") + ", by";
    for (const char16_t unit : text)
        note += " " + std::to_string(static_cast<unsigned>(unit));
    session.note(note);
    session.run(replaceAll(session.editor.context(), query, text));
    if (session.problem())
        return;
    const Document& after = session.editor.document();
    if (!session.editor.tracking() && objectsIn(after) != objectsIn(before))
        session.fail("an object is lost");
    if (!text.empty())
        checkAnchors(session, before, matches);
    // What was put in is not searched, so a match in there is no mistake.
    if (!text.starts_with(u'\u2603') || text.find(query.text) != std::u16string::npos)
        return;
    // Beside a field that shows some of the new text, other text can be a match now.
    for (const TextMatch& match : findAll(after, query))
        for (const StoryText& story : storyTexts(after))
            for (const Paragraph* paragraph : story.paragraphs)
                if (match.isReplaceable && paragraph->id == match.from.block &&
                    std::ranges::none_of(paragraph->objects, [](const InlineObject& object) {
                        return std::holds_alternative<Ref<Field>>(object);
                    }))
                    session.fail("a match is left");
}

// Goes to the next match, or the one before, and mostly replaces it.
void replaceNext(Session& session, const Choices& choices) {
    TextQuery query = chooseQuery(choices, 0);
    const Position from = session.editor.selection().head;
    const FindDirection direction =
        choices.pick(1, 3) == 2 ? FindDirection::Backward : FindDirection::Forward;
    std::optional<TextMatch> match = findText(session.editor.document(), query, from, direction);
    if (!match) {
        query = {u"o", false, false};
        match = findText(session.editor.document(), query, from, direction);
    }
    if (!match)
        return;
    session.select({match->from, match->to});
    if (choices.pick(2, 4) < 3)
        session.run(replaceMatch(session.editor.context(), query, choices.pick(2, 3) == 2 ? u"" : u"\u2603"));
}

} // namespace

std::vector<EditCommand> findCommands() {
    return {{"replace all", 6, replaceEverywhere}, {"replace a match", 4, replaceNext}};
}

} // namespace de::test::property

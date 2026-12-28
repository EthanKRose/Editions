#pragma once

#include "io/base/cancel_token.h"
#include "io/base/importer.h"
#include "io/base/limits.h"
#include "io/rtf/rtf_blocks.h"
#include "io/rtf/rtf_definitions.h"
#include "io/rtf/rtf_lexer.h"
#include "io/rtf/rtf_pictures.h"
#include "io/rtf/rtf_state.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace de {

// Internal to the RTF reader: one file while it is read. rtf_words.cpp has what each word does to it.
class RtfReading {
public:
    // Where the text of a group goes.
    enum class Place : std::uint8_t {
        Body,
        Nowhere,
        Fonts,
        Colors,
        Styles, // only its groups count
        Style,
        Defaults,
        ParagraphDefaults,
        Level,
        LevelText,
        OldList,
        OldListBefore,
        OldListAfter,
        Label,
        FieldCode,
        Picture,
        PropertyName,
        PropertyValue,
        Bookmark,
        Generator
    };
    enum class Script : std::uint8_t { Other, Ascii, High, East }; // that \af is about

    struct State {
        RtfLook look;
        RtfParagraph paragraph;
        Place place = Place::Body;
        bool isFirst = false; // of the groups with this place: its end is the end of what is there
        Script script = Script::Other;
        std::size_t replaced = 1;        // \uc: how many characters stand for one of Unicode
        std::size_t link = 0, field = 0; // numbers from 1
        bool opensField = false, isDeleted = false;
    };
    struct FieldDraft {
        std::u16string code;
        std::size_t link = 0;
    };

    RtfReading(std::string_view file, const Document& blank, bool keepsStyles, const Limits& limits,
               const CancelToken& cancel, ImportResult& result);

    // All of it. Throws RtfStopped.
    void read();
    bool endsOpen() const { return endsOpen_; } // the last paragraph has no end in the file
    std::vector<Block> takeBlocks() { return blocks.takeBlocks(); }

    // ---- For the words ----

    State& now() { return states.back(); }
    RtfLook& look() { return now().look; }
    RtfParagraph& paragraph() { return now().paragraph; }
    bool isIn(Place place) const { return states.back().place == place; }
    // From here to its end, the group has this place.
    void enter(Place place);
    void skipGroup(); // to its end, which counts as read
    void tell(LossSeverity severity, LossCode code, std::u16string_view what);
    void lose(std::u16string_view what) { tell(LossSeverity::Lost, LossCode::NotInFormat, what); }
    int inRange(int value, int least, int most); // told if it was not
    RtfLevel* levelNow(); // of the list or override that was read last; null if it has none yet
    const Limits& limits() const { return limits_; }
    void addText(std::u16string_view text);
    void addUnit(char16_t unit); // of \u, behind which are characters for old programs
    void addObject(InlineObject object);
    void endParagraph();
    void endCell();
    void endRow();
    void forBorders(const std::function<void(RtfBorder&)>& change); // that the last word was about

    std::string_view word; // that is read now
    RtfLexer lexer;
    std::vector<State> states;
    RtfBudget budget;
    RtfDefinitions definitions;
    RtfBlocks blocks;
    RtfLook plain; // after \plain
    int codePage = 1252;
    bool isFromMac = false; // from the text system of macOS

    int fontNow = 0;
    std::optional<std::uint32_t> colorNow;
    RtfStyle style;
    bool isStyleWanted = true;
    bool isInOverrides = false;
    RtfPicture picture;
    RtfOldList oldList;
    bool hasOldList = false;
    std::vector<FieldDraft> fields;
    std::string collectedName; // of a property of a picture
    std::u16string collected;

    RtfRowFormat row;
    enum class Edges : std::uint8_t { None, Paragraph, Row, Cell };
    Edges edges = Edges::None; // whose borders forBorders() changes
    unsigned border = 0;       // which of them, as bits
    TabStop tab;               // the next one

    SectionProps pageSaid;
    std::optional<Emu> tabDistance;
    bool isNewSection = false, isNewPage = true; // the next content starts a section

private:
    void open();
    void close();
    void finish(State& closed);
    void run(const RtfToken& token);
    void runSymbol(unsigned char symbol);
    void addByte(unsigned char byte, std::u16string& into);
    void addBytes(std::string_view bytes);
    void endBytes(); // a character of two bytes that has only one
    int textFont() const;
    int codePageNow() const;
    void finishFont();
    void finishStyle(State& closed);
    void finishField(const State& closed);
    void buildOnce();
    NumId oldListNow();
    void startSection();

    const Limits& limits_;
    const CancelToken& cancel_;
    ImportResult& result_;
    bool isBuilt_ = false, endsOpen_ = false, isStarred_ = false;
    std::size_t tokens_ = 0;
    std::size_t toSkip_ = 0;       // characters behind one of Unicode
    std::optional<int> firstByte_; // the code page of a character of which the second byte is missing
    std::vector<RtfOldList> oldLists_;
    std::map<RtfOldList, NumId> bullets_;
    std::size_t lastOldList_ = 0; // of the paragraph before
    NumId lastOldId_;
    State last_; // at the end of the file
};

// What a word does. `number` is what it has behind it.
using RtfWord = void (*)(RtfReading& reading, std::optional<int> number);
const std::unordered_map<std::string_view, RtfWord>& rtfWords();

} // namespace de

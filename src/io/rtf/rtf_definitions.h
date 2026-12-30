#pragma once

#include "core/model/document.h"
#include "core/style/resolver.h"
#include "io/rtf/rtf_state.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace de {

// Internal to the RTF reader.

struct RtfFont {
    std::u16string name;
    std::optional<int> charset, codePage;
};

struct RtfStyle {
    bool isCharacter = false;
    int number = 0;
    std::u16string name;
    std::optional<int> basedOn, next, link, priority;
    bool isHidden = false, isQuick = false;
    RtfLook look;
    RtfParagraph paragraph;
};

struct RtfLevel {
    int format = 0, start = 1, suffix = 0, alignment = 0;
    bool isLegal = false, neverRestarts = false;
    std::u16string text; // with the numbers 0 to 8 in the place of the levels, after its length
    RtfLook look;        // what is said of the label
    RtfParagraph paragraph;
};

struct RtfLevelOverride {
    bool hasStart = false, hasFormat = false;
    RtfLevel level;
};

struct RtfList {
    int id = 0;
    std::vector<RtfLevel> levels;
};

struct RtfListOverride {
    int id = 0, number = 0; // \listid, \ls
    std::vector<RtfLevelOverride> levels;
};

// A list as programs before Word 97 say it.
struct RtfOldList {
    bool isBulleted = false;
    NumberFormat format = NumberFormat::Decimal;
    int start = 1;
    std::optional<int> font;
    std::u16string before, after;

    friend auto operator<=>(const RtfOldList&, const RtfOldList&) = default;
};

// With what it owns.
std::size_t bytesOf(const RunProps& props);
std::size_t bytesOf(const ParagraphProps& props);

// The tables at the start of a file, and what the numbers in the text mean by them. An RTF file says all
// formatting of each text, and the model only what is another one than its style has.
class RtfDefinitions {
public:
    // The styles of `blank` stay but for those that the file has too. With `keepsStyles`, all of them stay:
    // text of the file in a style of the same name gets the difference as formatting of its own.
    RtfDefinitions(const Document& blank, bool keepsStyles, RtfBudget& budget);

    std::map<int, RtfFont> fonts;
    std::vector<std::optional<std::uint32_t>> colors; // empty: automatic
    std::vector<RtfStyle> styles;
    std::vector<RtfList> lists;
    std::vector<RtfListOverride> overrides;
    std::optional<RtfLook> defaultLook;
    std::optional<RtfParagraph> defaultParagraph;
    // The file leaves out what the style of a text says, as those of LibreOffice do.
    bool areStylesInherited = false;

    // Once, when all of the above is there and before what follows. `plain` is the look after \plain.
    void build(const RtfLook& plain);

    // Never null. Equal ones are shared.
    Ref<ParagraphProps> paragraph(const RtfParagraph& said, NumId oldList);
    Ref<RunProps> run(const RtfLook& said, int paragraphStyle);
    // For RtfParagraph::list. None if there is no such list.
    bool hasList(int number) const { return lists_.contains(number); }
    bool hasStyle(int number, bool isCharacter) const { return known_.contains({isCharacter, number}); }
    NumId addOldList(const RtfOldList& list);

    Border border(const RtfBorder& said) const;
    Shading shading(const RtfShade& said) const;

    // Into the document, with the numbering that addOldList() has made.
    void giveTo(Document& document) const;

private:
    // Effective properties. A paragraph that is in another list, or in none, has nothing of the level any
    // more.
    struct Look {
        Ref<ParagraphProps> all{}, withoutLevel{};
    };
    struct Known { // a style of the file
        StyleId id;
        bool isKept = false; // of `blank`, and stays
        Look look{};         // null: of characters
    };
    Color color(int number) const;
    std::optional<std::u16string> font(int number) const;
    bool isSign(const RtfLook& said) const;
    RunProps runOf(const RtfLook& said, bool all) const;
    ParagraphProps paragraphOf(const RtfParagraph& said, bool all, NumId oldList) const;
    ParagraphProps differenceOf(ParagraphProps wanted, const Look& base) const;
    Look lookIn(const Document& document, const std::optional<StyleId>& style);
    void overlayLevel(ParagraphProps& base, NumId list, std::uint32_t level) const;

    void nameStyles();
    void buildNumbering();
    NumberingLevel levelOf(const RtfLevel& said, std::uint32_t index) const;
    void buildDefaults(const RtfLook& plain);
    void buildStyles();
    void buildCharacterStyle(const RtfStyle& said, std::map<int, RunProps>& done);
    void buildParagraphStyle(const RtfStyle& said, std::map<int, RunProps>& done);
    std::vector<std::size_t> basesFirst(); // cuts circles, and chains that are too long
    Style styleFor(const RtfStyle& said) const;
    void put(Style style);

    bool keepsStyles_;
    RtfBudget& budget_;
    Document document_; // that has only styles and lists
    StyleSheet sheet_;
    std::map<StyleId, std::size_t, std::less<>> places_; // in the sheet
    Numbering numbering_;
    std::map<std::uint64_t, std::vector<Ref<ParagraphProps>>> levels_; // of the lists of the file, by NumId
    std::uint64_t lastList_ = 0, lastDefinition_ = 0;
    std::map<int, NumId> lists_;
    std::map<std::pair<bool, int>, Known> known_; // by kind and number
    Look rootParagraph_, normal_;                 // below all styles, and of the default one
    Ref<RunProps> rootRun_;
    StyleResolver resolver_;

    std::map<std::pair<RtfParagraph, NumId>, Ref<ParagraphProps>> paragraphs_;
    std::map<std::pair<int, RtfLook>, Ref<RunProps>> runs_;
    std::map<std::pair<int, int>, Ref<RunProps>> bases_; // by the styles of paragraph and characters
};

} // namespace de

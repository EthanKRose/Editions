#pragma once

#include "core/model/ids.h"
#include "core/model/opaque.h"
#include "core/model/properties.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace de {

// List definitions, a mirror of .docx (SPEC 4.4). Labels are derived, never stored. Equality is deep.

enum class LabelSuffix : std::uint8_t { Tab, Space, Nothing };

struct NumberingLevel {
    std::uint32_t level = 0; // from 0
    NumberFormat format = NumberFormat::Decimal;
    std::u16string text; // "%1.%2" holds the numbers of levels 0 and 1
    std::uint32_t start = 1;
    std::optional<std::uint32_t> restartAfter; // w:lvlRestart; 0 is never, empty is after any higher level
    bool legal = false;                        // show the numbers of all levels as decimals
    LabelSuffix suffix = LabelSuffix::Tab;
    Alignment alignment = Alignment::Start;
    std::optional<StyleId> paragraphStyle; // the style tied to this level
    Ref<ParagraphProps> paragraph = emptyOf<ParagraphProps>();
    Ref<RunProps> run = emptyOf<RunProps>(); // of the label
    UnknownProps unknown;
};
bool operator==(const NumberingLevel&, const NumberingLevel&);

struct AbstractNumbering {
    AbstractNumId id;
    std::vector<NumberingLevel> levels;
    std::optional<StyleId> styleLink;    // this is the definition behind that numbering style
    std::optional<StyleId> numStyleLink; // the levels are in that numbering style
    UnknownProps unknown;
};
bool operator==(const AbstractNumbering&, const AbstractNumbering&);

struct LevelOverride {
    std::uint32_t level = 0;
    std::optional<std::uint32_t> start;
    std::optional<NumberingLevel> definition;
    UnknownProps unknown = {};
};
bool operator==(const LevelOverride&, const LevelOverride&);

// What a paragraph refers to: one running count over an abstract definition.
struct NumberingInstance {
    NumId id;
    AbstractNumId abstractId;
    std::vector<LevelOverride> overrides;
    UnknownProps unknown = {};
};
bool operator==(const NumberingInstance&, const NumberingInstance&);

// In file order.
struct Numbering {
    std::vector<AbstractNumbering> abstracts;
    std::vector<NumberingInstance> instances;
    UnknownProps unknown = {}; // such as the pictures of picture bullets

    // nullptr if there is none. Linear.
    const NumberingInstance* findInstance(NumId id) const;
    const AbstractNumbering* findAbstract(AbstractNumId id) const;
};
bool operator==(const Numbering&, const Numbering&);

} // namespace de

#pragma once

#include "core/model/document.h"
#include "core/style/list_level.h"
#include "core/style/resolver.h"
#include "core/style/style_index.h"
#include "io/rtf/rtf_look_writer.h"

#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace de {

// Internal to the RTF writer. Gives numbers to the styles and lists that it meets, and writes them, for the
// start of a file. Points into the document and the writer of looks, which must outlive it.
class RtfDefinitionWriter {
public:
    RtfDefinitionWriter(const Document& document, StyleResolver& resolver, RtfLookWriter& looks);

    // Gives a number to each style, also to those that nothing uses.
    void addAllStyles();
    // The word that puts text into the style, or nothing for the default one and for one that does not exist.
    std::string paragraphStyle(std::string_view id);
    std::string characterStyle(std::string_view id);
    // The words that put a paragraph into the list. Nothing for one that does not exist or has no such level.
    std::string list(NumId list, std::uint32_t level);

    // What the document says for all text.
    std::string defaults();
    // Of the styles and lists that have a number.
    std::string styleSheet();
    std::string listTables();

private:
    using Key = std::pair<StyleKind, std::string_view>;

    int numberOf(StyleKind kind, std::string_view id);
    std::string style(const Style& style, int number);
    std::string relation(std::string_view word, StyleKind kind, const std::optional<StyleId>& id) const;
    std::string level(const NumberingLevel& level);

    const Document& document_;
    StyleResolver& resolver_;
    RtfLookWriter& looks_;
    StyleIndex styles_;
    ListLevels levels_;
    std::map<Key, int> numbers_;
    std::vector<const Style*> met_; // by number; the first is the default one, and may be null
    std::map<NumId, int> listNumbers_;
    std::vector<NumId> lists_;
};

} // namespace de

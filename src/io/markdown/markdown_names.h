#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Internal to src/io/markdown: what the reader makes and the writer knows again.

// Names of styles, by which the writer goes: other programs have IDs of their own for them.
inline constexpr std::u16string_view quoteName = u"Quote";
inline constexpr std::u16string_view codeBlockName = u"HTML Preformatted";
inline constexpr std::u16string_view codeName = u"HTML Code";
inline constexpr std::u16string_view pictureName = u"Linked Picture"; // of the text that pictureText() gives
inline constexpr std::u16string_view languageName = u"Code: ";        // and then the language of a code block

inline constexpr std::size_t longestLanguage = 40;
inline constexpr std::size_t mostQuotes = 8; // one inside of the other

// Whether it can be in the name of a style and behind the fence of a code block.
bool isLanguage(std::string_view name);

// A picture that is not in the document.
struct PictureName {
    std::u16string alt, address;

    friend bool operator==(const PictureName&, const PictureName&) = default;
};
// As ![alt](address), in which some characters are changed so that its end can be found.
std::u16string pictureText(const PictureName& picture);
// The pictures of which the text consists. Nothing if there is anything else in it.
std::optional<std::vector<PictureName>> picturesIn(std::u16string_view text);

} // namespace de

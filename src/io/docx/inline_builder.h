#pragma once

#include "core/model/inline.h"
#include "io/docx/docx_reading.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace de {

// Internal to the .docx importer: text with runs and objects that keeps rule 2 of SPEC 4.3 while it grows.
class InlineBuilder {
public:
    std::uint32_t size() const { return static_cast<std::uint32_t>(content_.text.size()); }

    // Legal text (SPEC 4.1) without object characters.
    void add(std::u16string_view text, Run look, DocxReading& document) {
        if (text.empty())
            return;
        const bool goesOn = !content_.runs.empty() && sameAttributes(content_.runs.back(), look);
        if (!goesOn)
            document.countInline();
        content_.text += text;
        look.end = size();
        if (goesOn)
            content_.runs.back().end = look.end;
        else
            content_.runs.push_back(std::move(look));
    }
    void add(InlineObject object, Run look, DocxReading& document) {
        document.countInline();
        content_.objects.push_back(std::move(object));
        add(std::u16string_view(&objectCharacter, 1), std::move(look), document);
    }

    InlineSlice take() { return std::move(content_); }

private:
    InlineSlice content_;
};

} // namespace de

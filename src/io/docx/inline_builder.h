#pragma once

#include "core/model/inline.h"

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
    void add(std::u16string_view text, const Ref<RunProps>& props) {
        if (text.empty())
            return;
        content_.text += text;
        Run run;
        run.end = size();
        run.props = props;
        if (!content_.runs.empty() && sameAttributes(content_.runs.back(), run))
            content_.runs.back().end = run.end;
        else
            content_.runs.push_back(std::move(run));
    }
    void add(InlineObject object, const Ref<RunProps>& props) {
        content_.objects.push_back(std::move(object));
        add(std::u16string_view(&objectCharacter, 1), props);
    }

    InlineSlice take() { return std::move(content_); }

private:
    InlineSlice content_;
};

} // namespace de

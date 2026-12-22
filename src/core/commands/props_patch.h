#pragma once

#include "core/model/properties.h"

#include <functional>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace de {

// What a formatting command does to each field of a property struct: set it, clear it, which returns it to
// the inherited value, or leave it alone. A plain value:
//
//     RunPropsPatch().set(&RunProps::bold, true).clear(&RunProps::size)
template <class Props> class PropsPatch {
public:
    template <class Value>
    PropsPatch& set(std::optional<Value> Props::* field, std::type_identity_t<Value> value) {
        changes_.push_back([field, value = std::move(value)](Props& props) { props.*field = value; });
        return *this;
    }
    template <class Value> PropsPatch& clear(std::optional<Value> Props::* field) {
        changes_.push_back([field](Props& props) { (props.*field).reset(); });
        return *this;
    }

    // The properties after all changes, in the order they were given.
    Props applied(Props props) const {
        for (const auto& change : changes_)
            change(props);
        return props;
    }

private:
    std::vector<std::function<void(Props&)>> changes_;
};

using RunPropsPatch = PropsPatch<RunProps>;
using ParagraphPropsPatch = PropsPatch<ParagraphProps>;

} // namespace de

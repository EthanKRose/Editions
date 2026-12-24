#include "io/base/loss_report.h"

#include "core/text/legal_text.h"

#include <algorithm>

namespace de {

bool LossReport::hasLoss() const {
    return std::ranges::any_of(items, [](const LossItem& i) { return i.severity == LossSeverity::Lost; });
}

void LossReport::add(LossSeverity severity, LossCode code, std::u16string_view detail,
                     std::optional<Position> first) {
    if (detail.size() > longestDetail)
        detail = detail.substr(0, longestDetail - (insideSurrogatePair(detail, longestDetail) ? 1 : 0));
    const auto find = [&] {
        return std::ranges::find_if(items, [&](const LossItem& item) {
            return item.severity == severity && item.code == code && item.detail == detail;
        });
    };
    auto known = find();
    if (known == items.end() && items.size() >= mostItems) {
        code = LossCode::More;
        detail = {};
        known = find();
    }
    if (known != items.end())
        ++known->count;
    else
        items.push_back({severity, code, std::u16string(detail), 1, first});
}

} // namespace de

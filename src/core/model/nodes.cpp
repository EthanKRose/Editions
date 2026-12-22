#include "core/model/nodes.h"

#include <functional>
#include <string_view>
#include <utility>

namespace de {

bool sameAttributes(const Run& a, const Run& b) {
    const auto equal = [](const auto& x, const auto& y) { return x == y || (x && y && *x == *y); };
    return a.link == b.link && equal(a.props, b.props) && equal(a.marks, b.marks);
}

Blob::Blob(std::vector<std::byte> bytes)
    : bytes_(std::make_shared<const std::vector<std::byte>>(std::move(bytes))) {
    const std::string_view characters(reinterpret_cast<const char*>(bytes_->data()), bytes_->size());
    hash_ = std::hash<std::string_view>{}(characters);
}

std::span<const std::byte> Blob::bytes() const {
    if (!bytes_)
        return {};
    return *bytes_;
}

bool operator==(const Blob& a, const Blob& b) {
    if (a.bytes_ == b.bytes_)
        return true;
    return a.bytes_ && b.bytes_ && a.hash_ == b.hash_ && *a.bytes_ == *b.bytes_;
}

} // namespace de

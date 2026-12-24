#include "io/docx/part_name.h"

#include "io/base/unicode.h"

#include <algorithm>
#include <vector>

namespace de {

namespace {

int hexDigit(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

std::vector<std::string_view> segmentsOf(std::string_view path) {
    std::vector<std::string_view> segments;
    while (true) {
        const std::size_t slash = path.find('/');
        segments.push_back(path.substr(0, slash));
        if (slash == std::string_view::npos)
            return segments;
        path.remove_prefix(slash + 1);
    }
}

} // namespace

std::optional<std::string> partKey(std::string_view name) {
    std::string key;
    for (std::size_t i = 0; i < name.size(); ++i) {
        char c = name[i];
        const int high = c == '%' && i + 2 < name.size() ? hexDigit(name[i + 1]) : -1;
        const int low = high < 0 ? -1 : hexDigit(name[i + 2]);
        if (low >= 0) {
            c = static_cast<char>(static_cast<unsigned char>(high * 16 + low));
            i += 2;
            if (c == '/')
                return {};
        }
        if (c == '\\' || static_cast<unsigned char>(c) < 0x20)
            return {};
        key += c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    const bool hasDrive = key.size() > 1 && key[1] == ':' && isLetter(key[0]);
    const auto isBad = [](std::string_view s) { return s.empty() || s == "." || s == ".."; };
    if (hasDrive || !isUtf8(key) || std::ranges::any_of(segmentsOf(key), isBad))
        return {};
    return key;
}

std::optional<std::string> resolveTarget(std::string_view source, std::string_view target) {
    target = target.substr(0, target.find_first_of("#?"));
    if (target.empty())
        return {};
    std::vector<std::string_view> path;
    if (target.starts_with('/')) {
        target.remove_prefix(1);
    } else {
        path = segmentsOf(source);
        path.pop_back(); // the name of the source itself
    }
    for (const std::string_view segment : segmentsOf(target)) {
        if (segment == "..") {
            if (path.empty())
                return {};
            path.pop_back();
        } else if (segment != ".") {
            path.push_back(segment);
        }
    }
    std::string name;
    for (const std::string_view segment : path) {
        name += name.empty() ? "" : "/";
        name += segment;
        if (segment.empty()) // two slashes, or one at the end
            return {};
    }
    if (!partKey(name))
        return {};
    return name;
}

std::string relationshipsNameOf(std::string_view source) {
    const std::size_t slash = source.rfind('/');
    const std::size_t begin = slash == std::string_view::npos ? 0 : slash + 1;
    return std::string(source.substr(0, begin)) + "_rels/" + std::string(source.substr(begin)) + ".rels";
}

bool isRelationshipsKey(std::string_view key) {
    const std::string_view folder = key.substr(0, key.rfind('/') + 1); // npos + 1 is 0
    return key.ends_with(".rels") && (folder == "_rels/" || folder.ends_with("/_rels/"));
}

} // namespace de

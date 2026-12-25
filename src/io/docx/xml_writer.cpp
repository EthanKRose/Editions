#include "io/docx/xml_writer.h"

#include "io/base/unicode.h"
#include "io/docx/xml_text.h"

#include <algorithm>
#include <cassert>
#include <utility>

namespace de {

namespace {

constexpr std::string_view declarationOf = "xmlns";

void appendEscaped(std::string& xml, std::string_view text, bool isAttribute) {
    for (const char c : legalXml(text)) {
        if (c == '&')
            xml += "&amp;";
        else if (c == '<')
            xml += "&lt;";
        else if (c == '>') // ]]> is not allowed in text
            xml += "&gt;";
        else if (c == '"' && isAttribute)
            xml += "&quot;";
        else if (c == '\r' || (isAttribute && (c == '\n' || c == '\t'))) // a reader would change them
            xml += c == '\r' ? "&#13;" : c == '\n' ? "&#10;" : "&#9;";
        else
            xml += c;
    }
}

} // namespace

XmlWriter::XmlWriter() : xml_("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n") {}

void XmlWriter::closeTag() {
    if (isTagOpen_)
        xml_ += '>';
    isTagOpen_ = false;
}

void XmlWriter::start(std::string_view name) {
    Opened opened{std::string(name), xml_.size(), isTagOpen_, 0};
    closeTag();
    xml_ += '<';
    xml_ += name;
    opened.nameEnd = xml_.size();
    open_.push_back(std::move(opened));
    isTagOpen_ = true;
}

void XmlWriter::endOrDrop() {
    assert(!open_.empty());
    if (!isTagOpen_ || xml_.size() != open_.back().nameEnd) {
        end();
        return;
    }
    xml_.resize(open_.back().start);
    isTagOpen_ = open_.back().wasTagOpen;
    open_.pop_back();
}

bool XmlWriter::isDeclared(std::string_view prefix, std::string_view uri) const {
    const auto inForce = std::find_if(declarations_.rbegin(), declarations_.rend(),
                                      [&](const auto& d) { return d.binding.prefix == prefix; });
    return inForce != declarations_.rend() && inForce->binding.uri == uri;
}

bool XmlWriter::isInForce(std::string_view prefix) const {
    return std::ranges::any_of(declarations_, [&](const auto& d) { return d.binding.prefix == prefix; });
}

void XmlWriter::end() {
    assert(!open_.empty());
    if (isTagOpen_)
        xml_ += "/>";
    else
        xml_ += "</" + open_.back().name + ">";
    isTagOpen_ = false;
    while (!declarations_.empty() && declarations_.back().depth == open_.size())
        declarations_.pop_back();
    open_.pop_back();
}

void XmlWriter::attribute(std::string_view name, std::string_view value) {
    assert(isTagOpen_);
    xml_ += ' ';
    xml_ += name;
    xml_ += "=\"";
    appendEscaped(xml_, value, true);
    xml_ += '"';
    if (!name.starts_with(declarationOf))
        return;
    const std::string_view prefix = name.substr(declarationOf.size());
    if (prefix.empty() || prefix.front() == ':')
        declarations_.push_back(
            {open_.size(), {std::string(prefix.substr(prefix.empty() ? 0 : 1)), std::string(value)}});
}

void XmlWriter::attribute(std::string_view name, std::u16string_view value) {
    attribute(name, toUtf8(value));
}

void XmlWriter::text(std::string_view text) {
    assert(!open_.empty());
    closeTag();
    appendEscaped(xml_, text, false);
}

void XmlWriter::text(std::u16string_view text) { this->text(toUtf8(text)); }

void XmlWriter::raw(std::string_view xml, std::span<const NamespaceBinding> namespaces) {
    startRaw(xml, namespaces, false);
}

std::size_t XmlWriter::openRaw(std::string_view xml, std::span<const NamespaceBinding> namespaces) {
    return startRaw(xml, namespaces, true);
}

void XmlWriter::closeRaw(std::string_view xml) {
    closeTag();
    xml_ += xml;
    while (!declarations_.empty() && declarations_.back().depth == open_.size())
        declarations_.pop_back();
    open_.pop_back();
}

std::string_view XmlWriter::written() {
    closeTag();
    return xml_;
}

void XmlWriter::replace(std::size_t from, std::size_t to, std::string_view xml) {
    assert(open_.empty() || open_.back().start <= from);
    xml_.replace(from, to - from, xml);
}

std::size_t XmlWriter::startRaw(std::string_view xml, std::span<const NamespaceBinding> namespaces,
                                bool staysOpen) {
    assert(!open_.empty() && xml.starts_with('<'));
    closeTag();
    const std::size_t start = xml_.size();
    std::vector<NamespaceBinding> added;
    const std::size_t nameEnd = std::min(xml.find_first_of(" \t\r\n/>"), xml.size());
    xml_ += xml.substr(0, nameEnd);
    for (const NamespaceBinding& binding : namespaces) {
        if (isDeclared(binding.prefix, binding.uri))
            continue;
        xml_ += binding.prefix.empty() ? " xmlns=\"" : " xmlns:" + binding.prefix + "=\"";
        appendEscaped(xml_, binding.uri, true);
        xml_ += '"';
        added.push_back(binding);
    }
    const std::size_t rest = xml_.size();
    xml_ += xml.substr(nameEnd);
    if (staysOpen) {
        open_.push_back({"", start, false, 0});
        for (NamespaceBinding& binding : added)
            declarations_.push_back({open_.size(), std::move(binding)});
    }
    return rest;
}

std::string XmlWriter::finish() {
    assert(open_.empty());
    return std::exchange(xml_, {});
}

} // namespace de

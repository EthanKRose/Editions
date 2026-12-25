#pragma once

#include "core/model/validate.h"
#include "io/base/unicode.h"
#include "io/docx/docx_importer.h"
#include "io/docx/opc_package.h"
#include "support/build.h"
#include "support/docx_file.h"
#include "support/package.h"
#include "support/xml.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Small .docx files from short XML, and what the importer makes of them:
//
//     read(docx("<w:p><w:r><w:t>Hello</w:t></w:r></w:p>", {styles("<w:style .../>")}))
namespace de::test {

inline Result<ImportResult> tryRead(std::string_view file, const Limits& limits = {},
                                    const CancelToken& cancel = {}) {
    MemorySource source(bytesOf(file));
    return DocxImporter().read(source, limits, cancel);
}

// The file must open and give a valid document.
inline ImportResult read(std::string_view file, const Limits& limits = {}) {
    auto result = tryRead(file, limits);
    INFO((result.ok() ? std::string() : result.error().message + ": " + result.error().context));
    REQUIRE(result.ok());
    const std::vector<Violation> violations = validate(result.value().document);
    INFO((violations.empty() ? std::string() : violations.front().message));
    REQUIRE(violations.empty());
    return std::move(result).value();
}

inline std::string errorOf(std::string_view file, const Limits& limits = {}) {
    const auto result = tryRead(file, limits);
    return result.ok() ? "" : result.error().message;
}

// One line for each item, such as "Lost UnknownElement w:x (2)".
inline std::vector<std::string> linesOf(const LossReport& report) {
    std::vector<std::string> lines;
    for (const LossItem& item : report.items) {
        std::string line = item.severity == LossSeverity::Preserved      ? "Preserved"
                           : item.severity == LossSeverity::Approximated ? "Approximated"
                                                                         : "Lost";
        switch (item.code) {
        case LossCode::UnknownElement:
            line += " UnknownElement ";
            break;
        case LossCode::DamagedPart:
            line += " DamagedPart ";
            break;
        case LossCode::More:
            line += " More ";
            break;
        case LossCode::NotInFormat: // these three are of text files
        case LossCode::Encoding:
        case LossCode::MarkupAsText:
            line += " OfTextFiles ";
            break;
        case LossCode::OutOfRange:
            line += " OutOfRange ";
            break;
        case LossCode::UnsupportedValue:
            line += " UnsupportedValue ";
            break;
        case LossCode::Repeated:
            line += " Repeated ";
            break;
        case LossCode::Repaired:
            line += " Repaired ";
            break;
        case LossCode::NotShown:
            line += " NotShown ";
            break;
        case LossCode::LinkedPicture:
            line += " LinkedPicture ";
            break;
        case LossCode::MissingTarget:
            line += " MissingTarget ";
            break;
        case LossCode::UnreadablePicture: // only a PDF export has these two
        case LossCode::Footnote:
            line += " of another format ";
            break;
        }
        line += toUtf8(item.detail);
        if (item.count != 1)
            line += " (" + std::to_string(item.count) + ")";
        lines.push_back(std::move(line));
    }
    return lines;
}

using Lines = std::vector<std::string>;

inline const Paragraph& paragraphAt(const ImportResult& result, std::size_t index) {
    return get<Paragraph>(body(result.document), index);
}

// The kept XML, or the kept values, of properties, one line each.
inline Lines keptIn(const UnknownProps& unknown) {
    Lines lines;
    for (const OpaqueXml& element : unknown.elements)
        lines.push_back(element.xml);
    for (const UnknownAttribute& attribute : unknown.attributes)
        lines.push_back(attribute.element + " " + attribute.name + "=" + attribute.value);
    return lines;
}

inline const OpaqueXml& opaqueAt(const Paragraph& paragraph, std::size_t index) {
    return *std::get<Ref<OpaqueInline>>(paragraph.objects.at(index))->xml;
}

} // namespace de::test

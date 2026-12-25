#include "fuzz/seeds.h"

#include "io/docx/zip.h"
#include "support/package.h"
#include "support/rich_docx.h"
#include "support/xml.h"

namespace fuzz {

std::vector<std::string> zipSeeds() {
    std::vector<RawEntry> odd = smallPackage();
    odd[2].isZip64 = true;
    odd[3].isStreamed = true;

    std::vector<RawEntry> packed = smallPackage();
    const std::string text = "<document>" + std::string(500, 'x') + "</document>";
    const auto bytes = bytesOf(text);
    const de::ZipEntry entry = de::pack("", {bytes.begin(), bytes.end()}).value();
    packed[2].packed.clear();
    for (const std::byte byte : entry.packed())
        packed[2].packed += static_cast<char>(byte);
    packed[2].method = entry.method;
    packed[2].crc = entry.crc;
    packed[2].size = entry.size;
    return {zipOf(smallPackage()), zipOf(packed), zipOf(odd)};
}

std::vector<std::string> descriptionSeeds() {
    const auto entries = smallPackage();
    return {entries[0].packed + '\0' + entries[1].packed};
}

std::vector<std::string> docxSeeds() {
    std::vector<RawEntry> entries = de::test::richDocx();
    std::string seed;
    for (const std::string_view name : docxParts)
        seed += (seed.empty() ? "" : std::string(1, '\0')) + entryNamed(entries, name).packed;
    return {seed};
}

std::vector<std::string> xmlSeeds() {
    return {
        R"(<?xml version="1.0" encoding="UTF-8"?><!--c--><w:document xmlns:w="urn:w" xmlns:r="urn:r" xmlns:mc="http://schemas.openxmlformats.org/markup-compatibility/2006" xmlns:w14="urn:14" mc:Ignorable="w14"><w:body><w:p w14:id="1"><w:r><w:t xml:space="preserve"> a &amp; &#x20AC; </w:t><mc:AlternateContent><mc:Choice Requires="w14"><v xmlns="urn:v" r:id="rId1"><x/></v></mc:Choice></mc:AlternateContent></w:r></w:p><![CDATA[<raw>]]><?pi x?></w:body></w:document>)",
        "<a b='1' c=\"2\">text&#13;<b xmlns='urn:b'/>\r\n</a>"};
}

} // namespace fuzz

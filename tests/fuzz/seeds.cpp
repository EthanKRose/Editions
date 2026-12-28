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

std::vector<std::string> textSeeds() {
    using namespace std::string_literals;
    return {"One\r\n\ttwo\x0C\xC3\xA9 \xF0\x9F\x98\x80\r\n\r\n", "\xEF\xBB\xBFz\nb\rc", "caf\xE9 \x80\n",
            "\xFF\xFEz\0=\xD8\x00\xDE\n\0"s, "\xFE\xFF\0a\0\r\0b"s};
}

std::vector<std::string> markdownSeeds() {
    std::vector<std::string> seeds{
        "# A *title* #\n\nText with **bold**, _it~~al~~ic_, `` co`de `` &amp; <b>html</b>\\\nline.  \nNext "
        "\\* [link](<a b> \"t\") ![p](q.png)\n\n---\n\n> quote\n>> - in it\n",
        "---\na: b\n---\n\n[c] ![d]\n\n[c]: u\n[d]: <v>\n't'\n[e]:\nw\n\n---\n",
        "- a\n  1. b\n\n     more\n  2. [ ] c\n- d\n\n      code\n\n7) x\n8)\n\n```c++\nint "
        "a;\n\n\tb``\n```\n",
        "| a | b |\n|:-:|--:|\n| **c** | `d\\|e` |\n\n[ref]: http://x.example/ 'T'\n[ref] "
        "<http://y.example>\n"
        "Setext\n===\n\n1\\. &#124; &#x1F600;"};
    seeds.emplace_back("[^1] a_b \\[d\\] [[c]] $x_{i}$\n\n[^1]: e f g\n\n[d]: e\n");
    seeds.emplace_back("```\n- [d]: e\n```\n\n```\n```\n\n[d]: e\n");
    return seeds;
}

} // namespace fuzz

#include "fuzz/seeds.h"

#include "io/base/byte_stream.h"
#include "io/docx/opc_package.h"
#include "io/docx/part_name.h"
#include "io/docx/zip.h"
#include "support/package.h"
#include "support/rich_docx.h"
#include "support/xml.h"

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace fuzz {

namespace {

std::string fixture(const std::string& name) {
    std::ifstream file(DE_FIXTURE_DIR "/" + name, std::ios::binary);
    if (!file)
        throw std::runtime_error("no fixture " + name);
    return {std::istreambuf_iterator<char>(file), {}};
}

// `entries` with the parts that a real file has instead of their own ones.
std::string seedOf(std::vector<RawEntry> entries, const std::string& file = {}) {
    if (!file.empty()) {
        de::MemorySource source(bytesOf(file));
        const de::OpcPackage package = de::OpcPackage::read(source, {}).value();
        const auto textOf = [](const de::Part& part) {
            std::string text;
            const auto bytes = de::OpcPackage::bytesOf(part).value();
            for (const std::byte each : bytes)
                text += static_cast<char>(each);
            return text;
        };
        const std::string name = package.mainPart()->entry.name;
        std::string main = textOf(*package.mainPart());
        for (const de::Relationship& each : package.relationships(name)) {
            const std::string kind = each.type.substr(each.type.rfind('/') + 1);
            const std::string id = kind == "header"      ? "h1"
                                   : kind == "footer"    ? "f1"
                                   : kind == "footnotes" ? "notes"
                                                         : kind;
            const std::string here = "word/" + id + ".xml";
            const auto target = de::resolveTarget(name, each.target);
            if (std::ranges::find(docxParts, here) == docxParts.end() || !target)
                continue;
            entryNamed(entries, here).packed = textOf(*package.find(*target));
            const std::string old = "\"" + each.id + "\"";
            if (const std::size_t at = main.find(old); at != std::string::npos)
                main.replace(at, old.size(), "\"" + id + "\"");
        }
        entryNamed(entries, "word/document.xml").packed = main;
    }
    std::string seed;
    for (const std::string_view name : docxParts)
        seed += (seed.empty() ? "" : std::string(1, '\0')) + entryNamed(entries, name).packed;
    return seed;
}

} // namespace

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
    return {zipOf(smallPackage()), zipOf(packed), zipOf(odd), fixture("docx/garden.docx"),
            fixture("docx/textedit.docx")};
}

std::vector<std::string> descriptionSeeds() {
    const auto entries = smallPackage();
    return {entries[0].packed + '\0' + entries[1].packed};
}

std::vector<std::string> docxSeeds() {
    const std::vector<RawEntry> entries = de::test::richDocx();
    return {seedOf(entries), seedOf(entries, fixture("docx/garden.docx")),
            seedOf(entries, fixture("docx/textedit.docx"))};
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

std::vector<std::string> rtfSeeds() {
    const std::string styles =
        R"({\rtf1\ansi\ansicpg1252\deff0{\fonttbl{\f0\fcharset0 Arial;}{\f1\fcharset2 Symbol;}{\f2\fcharset128 M;}})"
        R"({\colortbl;\red255\green0\blue0;}{\*\defchp\fs20}{\*\defpap\sa100}{\stylesheet{\s0 Normal;}{\s1\sbasedon0\b\snext0 heading 1;})"
        R"({\*\cs2\additive\i\sbasedon3 Own;}}\paperw12240\margl1000\deftab500)"
        "\n"
        R"(\pard\plain\s1\qc\li200\fi-100\sb30\sl300\slmult1\tqr\tldot\tx900\brdrt\brdrs\brdrw15\brsp20 {\b\fs30 A\cs2 b}\'e9\u8364?\~\f1 a\par)"
        R"(\pard\rtlpar\plain\rtlch\af0\ltrch\f2\'83\'41\ul\cf1\highlight1\up6 x\sect\sectd\sbknone\line\tab\page y\par})";
    const std::string lists =
        R"({\rtf1{\*\listtable{\list{\listlevel\levelnfc0\levelstartat2{\leveltext\'02\'00.;}{\levelnumbers\'01;}\li720}{\listlevel\levelnfc23{\leveltext\'01\u8226 ?;}}\listid7}})"
        R"({\*\listoverridetable{\listoverride\listid7\listoverridecount1{\lfolevel\listoverridestartat\levelstartat5}\ls1}}\ls1\ilvl0{\listtext 2.\tab}one\par\ilvl1 two\par)"
        R"({\*\pn\pnlvlblt{\pntxtb -}}old\par{\field{\*\fldinst HYPERLINK "http://x.example/a" \\o "t"}{\fldrslt link}}{\field{\*\fldinst PAGE}{\fldrslt 3}}{\*\new x}{\footnote n}})";
    const std::string tables =
        R"({\rtf1\trowd\trgaph100\trleft-100\trrh300\clvmgf\clbrdrt\brdrs\cellx1000\clcbpat1\cellx3000 a\intbl\cell b\par c\cell\row\trowd\clvmrg\cellx1000\clmgf\cellx2000\clmrg\cellx3000)"
        R"(\intbl\cell x\cell y\cell\row\pard after{\pict\pngblip\picwgoal300\pichgoal200\piccropl20\picscalex50 89504e470d0a1a0a0000000d494844520000000100000002}{\pict\jpegblip\bin4 )"
        "\xFF\xD8\xFF\xE0"
        R"(}{\v h}{\deleted d}\par})";
    return {styles,
            lists,
            tables,
            fixture("rtf/garden.rtf"),
            fixture("rtf/libreoffice.rtf"),
            fixture("rtf/textedit.rtf")};
}

} // namespace fuzz

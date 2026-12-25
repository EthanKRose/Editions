#include "io/docx/xml.h"
#include "support/xml.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace std::string_view_literals;

namespace {

std::string problemOf(std::string_view text, const de::Limits& limits = {}) {
    const auto document = parseXml(text, limits);
    return document ? "" : document.error().message;
}

constexpr auto damaged = "the XML is damaged"sv;

std::string nested(std::size_t depth) {
    std::string xml;
    for (std::size_t i = 0; i < depth; ++i)
        xml += "<a>";
    for (std::size_t i = 0; i < depth; ++i)
        xml += "</a>";
    return xml;
}

} // namespace

TEST_CASE("elements are found by namespace, whatever the prefix") {
    const auto document = parseXml(R"(<?xml version="1.0"?><w:body xmlns:w="urn:w" xmlns="urn:d">
        <w:p/><!-- no element --><p/><x:p xmlns:x="urn:w" id="1"/><q xmlns=""/></w:body>)");
    REQUIRE(document.ok());
    const de::XmlElement body = document.value().root();
    CHECK(body.is("urn:w", "body"));
    CHECK(body.name() == "w:body");
    de::XmlElement child = body.firstChild();
    CHECK(child.is("urn:w", "p"));
    child = child.next();
    CHECK(child.is("urn:d", "p"));
    child = child.next();
    CHECK(child.is("urn:w", "p"));
    CHECK(child.name() == "x:p");
    CHECK(child.localName() == "p");
    child = child.next();
    CHECK(child.is("", "q"));
    CHECK_FALSE(child.next());
    CHECK_FALSE(child.firstChild());
    CHECK(body.child("urn:d", "p").name() == "p");
    CHECK_FALSE(body.child("urn:none", "p"));
}

TEST_CASE("a declaration of a namespace ends with its element") {
    const auto document = parseXml(R"(<a:x xmlns:a="urn:1"><a:y xmlns:a="urn:2"><a:z/></a:y><a:y/></a:x>)");
    REQUIRE(document.ok());
    const de::XmlElement first = document.value().root().firstChild();
    CHECK(first.namespaceUri() == "urn:2");
    CHECK(first.firstChild().namespaceUri() == "urn:2");
    CHECK(first.next().namespaceUri() == "urn:1");
}

TEST_CASE("an element tells which namespaces it declares") {
    const auto document = parseXml(
        R"(<w:a xmlns:w="urn:w" mc:Ignorable="x" xmlns:mc="urn:mc" xmlns="urn:d&amp;"><b xmlns=""/><c/></w:a>)");
    REQUIRE(document.ok());
    const de::XmlElement a = document.value().root();
    CHECK(a.declarations() ==
          std::vector<de::NamespaceBinding>{{"w", "urn:w"}, {"mc", "urn:mc"}, {"", "urn:d&"}});
    CHECK(a.firstChild().declarations() == std::vector<de::NamespaceBinding>{{"", ""}});
    CHECK(a.firstChild().next().declarations().empty());
}

TEST_CASE("attributes have the namespace of their own prefix only") {
    const auto document =
        parseXml(R"(<w:p xmlns="urn:d" xmlns:w="urn:w" w:val="a&amp;b" val="c" xml:space="preserve"/>)");
    REQUIRE(document.ok());
    const de::XmlElement p = document.value().root();
    CHECK(p.attribute("urn:w", "val") == "a&b");
    CHECK(p.attribute("", "val") == "c");
    CHECK(p.attribute("http://www.w3.org/XML/1998/namespace", "space") == "preserve");
    CHECK(p.attribute("urn:d", "val") == std::nullopt);
    const auto all = p.attributes();
    REQUIRE(all.size() == 3);
    CHECK(all[0].name == "w:val");
    CHECK(all[0].localName == "val");
    CHECK(all[0].namespaceUri == "urn:w");
    CHECK(all[1].namespaceUri.empty());
}

TEST_CASE("text keeps its spaces and leaves out that of children") {
    const auto document = parseXml("<t> a&lt;&#x20AC;<b>no</b><![CDATA[<c>]]><!--no--> </t>");
    REQUIRE(document.ok());
    CHECK(document.value().root().text() == " a<\xE2\x82\xAC<c> ");
    CHECK(parseXml("<t>  </t>").value().root().text() == "  ");
}

TEST_CASE("the XML of an element is what was read, with the namespaces it needs from outside") {
    constexpr auto inner =
        R"(<m:x a="1&#10;&quot;" r:id="rId1"><m:y xmlns:own="urn:own" own:z="2"> </m:y><!--c--><![CDATA[&]]><?p i?></m:x>)"sv;
    const auto document =
        parseXml(R"(<w:p xmlns:w="urn:w" xmlns:m="urn:m" xmlns:r="urn:r" xmlns:un="urn:unused">)" +
                 std::string(inner) + "</w:p>");
    REQUIRE(document.ok());
    const de::XmlElement x = document.value().root().firstChild();
    CHECK(x.xml() == inner);
    CHECK(x.namespaces() == std::vector<de::NamespaceBinding>{{"m", "urn:m"}, {"r", "urn:r"}});

    const auto again = de::XmlDocument::parseFragment(x.xml(), x.namespaces(), {});
    REQUIRE(again.ok());
    CHECK(again.value().root().is("urn:m", "x"));
    CHECK(again.value().root().xml() == inner);
    CHECK(again.value().root().namespaces() == x.namespaces());
    CHECK_FALSE(de::XmlDocument::parseFragment(x.xml(), {}, {}).ok());
}

TEST_CASE("a prefix that the element declares itself is not needed from outside") {
    // A second declaration of it on the element would make the XML unreadable.
    const auto document = parseXml(R"(<p:a xmlns:p="urn:1"><p:b xmlns:p="urn:2" p:c="3"><p:d/></p:b></p:a>)");
    REQUIRE(document.ok());
    CHECK(document.value().root().firstChild().namespaces().empty());
    CHECK(document.value().root().namespaces().empty());
}

TEST_CASE("prefixes that only the text of an attribute names are needed too") {
    const auto document = parseXml(
        R"(<a xmlns:mc="http://schemas.openxmlformats.org/markup-compatibility/2006" xmlns:w14="urn:14"
        xmlns:wps="urn:wps" xmlns:x15="urn:15" xmlns:un="urn:unused"
        xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:t="urn:types">
        <mc:Choice Requires="wps  none" mc:Ignorable="w14" mc:ProcessContent="x15:*" xsi:type="t:W3C"/></a>)");
    REQUIRE(document.ok());
    std::vector<std::string> prefixes;
    for (const auto& binding : document.value().root().firstChild().namespaces())
        prefixes.push_back(binding.prefix);
    CHECK(prefixes == std::vector<std::string>{"mc", "wps", "w14", "x15", "xsi", "t"});
}

TEST_CASE("an attribute and a text can be changed in place") {
    const auto document = parseXml(R"(<a r:id="rId1" xmlns:r="urn:r"><b>old<c/></b></a>)");
    REQUIRE(document.ok());
    const de::XmlElement a = document.value().root();
    a.setAttribute("r:id", "rId\"2\x01");
    a.setAttribute("new", "<");
    a.firstChild().setText("1 < 2\xFF");
    CHECK(a.attribute("urn:r", "id") == "rId\"2\xEF\xBF\xBD");
    CHECK(a.xml() ==
          "<a r:id=\"rId&quot;2\xEF\xBF\xBD\" xmlns:r=\"urn:r\" new=\"&lt;\"><b>1 &lt; 2\xEF\xBF\xBD"
          "</b></a>");
}

TEST_CASE("a child can be taken out, with all that is in it") {
    const auto document = parseXml("<a><b><c/></b>text<b/></a>");
    REQUIRE(document.ok());
    const de::XmlElement root = document.value().root();
    root.remove(root.firstChild());
    CHECK(root.xml() == "<a>text<b/></a>");
}

TEST_CASE("a carriage return is kept if it was written as a reference, and only then") {
    const auto document = parseXml("<a b='1&#13;2'>1&#13;2\r\n3\r4<!--\r--><![CDATA[\r\n]]><?p x\r?></a>");
    REQUIRE(document.ok());
    const de::XmlElement a = document.value().root();
    CHECK(a.text() == "1\r2\n3\n4\n");
    CHECK(a.xml() == "<a b=\"1&#13;2\">1&#13;2\n3\n4<!--\n--><![CDATA[\n]]><?p x\n?></a>");
    a.setText("x\r\ny");
    CHECK(a.xml() == "<a b=\"1&#13;2\">x&#13;\ny</a>");
    const std::string changed = a.xml();
    CHECK(parseXml(changed).value().root().text() == "x\r\ny");
}

TEST_CASE("UTF-16 is read in both orders, and a mark at the beginning of UTF-8") {
    const std::u16string_view text = u"\uFEFF<?xml version='1.0' encoding='UTF-16'?><a>\u20AC\U0001F469</a>";
    std::string little, big;
    for (const char16_t unit : text) {
        const char low = static_cast<char>(unit & 0xFFU), high = static_cast<char>(unit >> 8U);
        little += {low, high};
        big += {high, low};
    }
    for (const std::string& bytes : {little, big, little.substr(2), big.substr(2)}) {
        const auto document = parseXml(bytes);
        REQUIRE(document.ok());
        CHECK(document.value().root().text() == "\xE2\x82\xAC\xF0\x9F\x91\xA9");
    }
    CHECK(parseXml("\xEF\xBB\xBF<a>x</a>").value().root().text() == "x");
}

TEST_CASE("the encoding that XML declares must be the one it has") {
    const auto utf16 = [](std::string_view text) {
        std::string wide;
        for (const char c : text)
            wide += {c, '\0'};
        return wide;
    };
    for (const std::string_view good : {"UTF-8", "utf-8", "us-ascii", "ASCII"})
        CHECK(problemOf("<?xml version=\"1.0\" encoding='" + std::string(good) + "' ?><a/>").empty());
    CHECK(problemOf("<?xml version = '1.0' standalone='yes'?><a/>").empty());
    CHECK(problemOf(utf16("<?xml version='1.0' encoding='utf-16'?><a/>")).empty());
    CHECK(problemOf(utf16("<?xml version='1.0' encoding='UTF-16LE'?><a/>")).empty());
    for (const std::string_view other : {"ISO-8859-1", "windows-1252", "UTF-7", "UTF-32", ""}) {
        CAPTURE(other);
        CHECK(problemOf("<?xml version='1.0' encoding='" + std::string(other) + "'?><a/>") ==
              "the XML is in an encoding that Editions does not read");
    }
    CHECK(problemOf("<?xml version='1.0' encoding='UTF-16'?><a/>") == damaged);
    CHECK(problemOf(utf16("<?xml version='1.0' encoding='UTF-8'?><a/>")) == damaged);
    CHECK(problemOf(utf16("<?xml version='1.0' encoding='UTF-16BE'?><a/>")) == damaged);
    CHECK(problemOf("<?xml version='1.0' encoding=UTF-8?><a/>") == damaged);
    CHECK(problemOf("<?xml version='encoding=' encoding='UTF-8'?><a/>").empty());
}

TEST_CASE("a DOCTYPE is refused wherever it is and in every encoding") {
    CHECK(problemOf("<!DOCTYPE a><a/>").find("DOCTYPE") != std::string::npos);
    CHECK(problemOf("<?xml version='1.0'?> <!-- x --> <!DOCTYPE a [<!ENTITY b SYSTEM 'file:///etc/passwd'>]>"
                    "<a>&b;</a>")
              .find("DOCTYPE") != std::string::npos);
    CHECK_FALSE(problemOf("<a/><!DOCTYPE a>").empty());
    CHECK_FALSE(problemOf("<!doctype a><a/>").empty());
    std::string wide;
    for (const char c : "<!DOCTYPE a><a/>"sv)
        wide += {c, '\0'};
    CHECK(problemOf(wide).find("DOCTYPE") != std::string::npos);
    CHECK(problemOf("<a><![CDATA[<!DOCTYPE a>]]></a>").empty()); // text, no DOCTYPE
}

TEST_CASE("an unknown entity stays as it is written") {
    CHECK(parseXml("<a>&b;</a>").value().root().text() == "&b;");
}

TEST_CASE("damaged XML is refused") {
    for (const std::string_view text : {
             ""sv,
             "text"sv,
             "<a>"sv,
             "<a></b>"sv,
             "<a"sv,
             "<a b></a>"sv,
             "<a b='1></a>"sv,
             "</a>"sv,
             "<a/><b/>"sv, // two roots
             "<a>\0</a>"sv,
             "<a>\x01</a>"sv,
             "<a>\xFF</a>"sv, // no characters of XML
             "<a>\xEF\xBF\xBE</a>"sv,
             "<a b='\xED\xA0\x80'/>"sv, // U+FFFE, a surrogate
             "<a>&#0;b</a>"sv,
             "<a b='&#x1;'/>"sv,
             "<a>&#xD800;</a>"sv,      // nor as references
             "<a>&#4294967361;</a>"sv, // 65 if it wrapped around
             "<a b='1' b='2'/>"sv,
             "<x:a/>"sv,
             "<a x:b='1'/>"sv, // twice, and undeclared prefixes
             "<:a/>"sv,
             "<a:/>"sv,
             "<a xmlns:x=''/>"sv,
             "<a xmlns:x='urn:x' xmlns:x='urn:y'/>"sv,
             "\xFF\xFE<\0a"sv,
             "\xFF\xFE<\0a\0>\0\x3D\xD8<\0/\0a\0>\0"sv, // half a pair in UTF-16
         }) {
        CAPTURE(text);
        CHECK(problemOf(text) == damaged);
    }
    std::string many = "<a";
    for (int i = 0; i < 40; ++i)
        many += " b" + std::to_string(i) + "=''";
    CHECK(problemOf(many + "/>").empty());
    CHECK(problemOf(many + " b7=''/>") == damaged);
}

TEST_CASE("XML may be as deep as the limit and no deeper") {
    CHECK(problemOf(nested(256)).empty());
    CHECK(problemOf(nested(257)) == "levels of XML: at most 256");
    CHECK(problemOf(nested(200'000)) == "levels of XML: at most 256"); // and frees them without a stack
}

TEST_CASE("XML may have as many nodes as the limit and no more, whatever they are") {
    using Case = std::pair<std::string_view, std::size_t>;
    for (const auto& [node, count] :
         {Case{"<b/>", 1}, Case{"<b c='>'></b>", 2}, Case{"<b xmlns='' xmlns:d = \"'\" d:c='' />", 4},
          Case{"text", 1}, Case{" ", 1}, Case{"<!--<b c=''/>-->", 1}, Case{"<![CDATA[<b><b>]]>", 1},
          Case{"<?p <b/>?>", 1}}) {
        CAPTURE(node);
        std::string xml = "<?xml version='1.0'?>\n<a>"; // a node, but not what is before it
        for (int i = 0; i < 3; ++i) {
            xml += node;
            xml += "<c/>"; // so that two texts are two
        }
        xml += "</a>\n";
        de::Limits limits;
        limits.xmlNodes = 4 + 3 * count;
        CHECK(problemOf(xml, limits).empty());
        --limits.xmlNodes;
        CHECK(problemOf(xml, limits) == "XML nodes of a part: at most " + std::to_string(limits.xmlNodes));
    }
}

TEST_CASE("only what is a reference is taken for one") {
    CHECK(parseXml("<a><![CDATA[&#0;]]><!--&#0;--><?p &#0;?></a>").value().root().text() == "&#0;");
    CHECK(problemOf("<!--&#0;--><a/>").empty());
    CHECK(problemOf("<a b='>&#0;'/>") == damaged);
}

TEST_CASE("nothing but white space, comments and instructions is around the root") {
    CHECK(problemOf("<?xml version='1.0'?>\r\n\t <!--c--><?p?><a/> <!--c--><?p?>\n").empty());
    for (const std::string_view text : {"junk<a/>"sv, "<a/>junk"sv, "<a/>&#32;"sv, "<![CDATA[]]><a/>"sv,
                                        "<a/><![CDATA[x]]>"sv, "<a/></a>"sv}) {
        CAPTURE(text);
        CHECK(problemOf(text) == damaged);
    }
}

TEST_CASE("an XML part may be as long as the limit and no longer") {
    de::Limits limits;
    limits.xmlPart = 10;
    CHECK(problemOf("<a>xyz</a>", limits).empty());
    CHECK(problemOf("<a>xyz </a>", limits) == "an XML part: at most 10 bytes");
}

TEST_CASE("as many namespaces may be in force as the limit, counting those around") {
    de::Limits limits;
    limits.xmlNamespaces = 2;
    CHECK(problemOf("<a xmlns:b='urn:b'><c xmlns:d='urn:d'/><c xmlns:d='urn:d'/></a>", limits).empty());
    CHECK(problemOf("<a xmlns:b='urn:b'><c xmlns:d='urn:d'><e xmlns='urn:e'/></c></a>", limits) ==
          "XML namespaces in force: at most 2");
}

TEST_CASE("parsing ends when it is cancelled") {
    std::stop_source stop;
    stop.request_stop();
    const auto document = de::XmlDocument::parse(bytesOf("<a/>"), {}, stop.get_token());
    REQUIRE_FALSE(document.ok());
    CHECK(document.error().message == de::cancelledError().message);
}

// THROWAWAY SPIKE. docx -> small typed model with opaque nodes -> edit a word -> regenerate document.xml.
// Paragraphs and runs are rebuilt from the model, so this tests the real strategy, not an in-place XML patch.
#include <cstdio>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <variant>
#include <vector>
#include "miniz.h"
#include "pugixml.hpp"
using namespace pugi;
constexpr unsigned kParse = parse_full | parse_ws_pcdata; // keep whitespace, comments, CDATA, PIs, declaration
using Attrs = std::vector<std::pair<std::string, std::string>>;
struct Opaque { std::string xml; };                 // anything not understood, verbatim, at its position
struct Text { std::string s; };
struct Props { bool present = false; Attrs attrs; bool bold = false; std::vector<Opaque> items; }; // <w:b/> understood; the rest kept in order
struct Run { Attrs attrs; Props rPr; std::vector<std::variant<Text, Opaque>> content; };
struct Para { Attrs attrs; std::vector<std::variant<Run, Opaque>> kids; };
struct Model { std::vector<std::variant<Para, Opaque>> body; };
static bool is(const xml_node& n, const char* s) { return !std::strcmp(n.name(), s); }
static std::string raw(const xml_node& n) { std::ostringstream o; n.print(o, "", format_raw | format_no_declaration); return o.str(); }
static Attrs attrs(const xml_node& n) { Attrs a; for (auto x : n.attributes()) a.push_back({x.name(), x.value()}); return a; }
static void put(xml_node n, const Attrs& a) { for (auto& [k, v] : a) n.append_attribute(k.c_str()) = v.c_str(); }
static void put(xml_node n, const Opaque& o) { n.append_buffer(o.xml.data(), o.xml.size(), kParse | parse_fragment); }
Run readRun(const xml_node& r) {
    Run m; m.attrs = attrs(r);
    for (auto c : r) {
        if (is(c, "w:rPr")) { m.rPr.present = true; m.rPr.attrs = attrs(c); for (auto p : c) { if (is(p, "w:b") && !p.first_attribute()) m.rPr.bold = true; m.rPr.items.push_back({raw(p)}); } }
        else if (is(c, "w:t")) m.content.push_back(Text{c.text().get()});
        else m.content.push_back(Opaque{raw(c)});
    }
    return m;
}
Model read(const xml_node& body) {
    Model m;
    for (auto b : body) {
        if (!is(b, "w:p")) { m.body.push_back(Opaque{raw(b)}); continue; }
        Para p; p.attrs = attrs(b);
        for (auto k : b) { if (is(k, "w:r")) p.kids.push_back(readRun(k)); else p.kids.push_back(Opaque{raw(k)}); }
        m.body.push_back(std::move(p));
    }
    return m;
}
void write(const Model& m, xml_node body) {
    for (auto& b : m.body) {
        if (auto* o = std::get_if<Opaque>(&b)) { put(body, *o); continue; }
        auto& p = std::get<Para>(b); auto pn = body.append_child("w:p"); put(pn, p.attrs);
        for (auto& k : p.kids) {
            if (auto* o = std::get_if<Opaque>(&k)) { put(pn, *o); continue; }
            auto& r = std::get<Run>(k); auto rn = pn.append_child("w:r"); put(rn, r.attrs);
            if (r.rPr.present) { auto rp = rn.append_child("w:rPr"); put(rp, r.rPr.attrs); for (auto& i : r.rPr.items) put(rp, i); }
            for (auto& c : r.content) { if (auto* o = std::get_if<Opaque>(&c)) { put(rn, *o); continue; }
                auto& s = std::get<Text>(c).s; auto t = rn.append_child("w:t");
                if (!s.empty() && (s.front() == ' ' || s.back() == ' ')) t.append_attribute("xml:space") = "preserve";
                t.text() = s.c_str(); }
        }
    }
}
int main(int argc, char** argv) {
    if (argc != 5) return std::puts("usage: docx_edit in.docx out.docx word replacement"), 2;
    mz_zip_archive in{}, out{};
    if (!mz_zip_reader_init_file(&in, argv[1], 0) || !mz_zip_writer_init_file(&out, argv[2], 0)) return std::puts("cannot open"), 1;
    int edits = 0;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&in); ++i) {
        mz_zip_archive_file_stat st; mz_zip_reader_file_stat(&in, i, &st);
        if (std::strcmp(st.m_filename, "word/document.xml")) { if (!mz_zip_writer_add_from_zip_reader(&out, &in, i)) return std::puts("copy failed"), 1; continue; }
        if (st.m_uncomp_size > 64u << 20) return std::puts("part too large"), 1;
        size_t n; void* d = mz_zip_reader_extract_to_heap(&in, i, &n, 0); xml_document x; auto ok = x.load_buffer(d, n, kParse); mz_free(d);
        if (!ok) return std::puts(ok.description()), 1;
        auto body = x.child("w:document").child("w:body"); Model m = read(body); std::string w = argv[3];
        for (auto& b : m.body) if (auto* p = std::get_if<Para>(&b)) for (auto& k : p->kids) if (auto* r = std::get_if<Run>(&k)) for (auto& c : r->content) if (auto* t = std::get_if<Text>(&c))
            if (auto at = t->s.find(w); !edits && at != std::string::npos) { t->s.replace(at, w.size(), argv[4]); ++edits; }
        while (body.first_child()) body.remove_child(body.first_child());
        write(m, body); std::ostringstream o; x.save(o, "", format_raw); auto s = o.str();
        if (!mz_zip_writer_add_mem(&out, st.m_filename, s.data(), s.size(), MZ_DEFAULT_LEVEL)) return 1;
    }
    bool fin = mz_zip_writer_finalize_archive(&out) && mz_zip_writer_end(&out); mz_zip_reader_end(&in);
    std::printf("edited %d word(s)\n", edits); return fin && edits == 1 ? 0 : 1;
}

// THROWAWAY SPIKE. See README.md.
#include "shaper.h"
#include <QtWidgets>
#include <QtGui/qrawfont.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
static QString qs(const std::u16string& s) { return QString::fromUtf16(s.data(), s.size()); }
static QFont toFont(const FontKey& k) { QFont f(QString::fromStdString(k.family)); f.setPixelSize(int(k.px)); f.setHintingPreference(QFont::PreferNoHinting); if (!k.style.empty()) f.setStyleName(QString::fromStdString(k.style)); return f; }

struct QtParagraph : Paragraph {
    QTextLayout tl;
    QtParagraph(const std::u16string& t, const std::vector<StyleRun>& rs) : tl(qs(t)) {
        QList<QTextLayout::FormatRange> fr;
        for (auto& r : rs) { QTextLayout::FormatRange f; f.start = r.start; f.length = r.len; f.format.setFont(toFont(r.font)); fr << f; }
        tl.setFont(toFont(rs[0].font)); tl.setFormats(fr);
        QTextOption o; o.setUseDesignMetrics(true); o.setWrapMode(QTextOption::WrapAnywhere); tl.setTextOption(o);
    }
    std::vector<float> advances() override {
        // clusters: distribute from glyph runs, which carry string indexes (Qt >= 6.5)
        std::vector<float> a(tl.text().size(), 0.f);
        tl.beginLayout(); auto l = tl.createLine(); l.setLineWidth(1e7); tl.endLayout();
        for (auto& g : l.glyphRuns(-1, -1, QTextLayout::RetrieveAll)) {
            if (g.isRightToLeft()) continue; // measured per cluster below
            auto idx = g.stringIndexes(); auto adv = g.rawFont().advancesForGlyphIndexes(g.glyphIndexes(), QRawFont::UseDesignMetrics);
            auto pos = g.positions(); // position differences include kerning; the font's own advances do not
            std::vector<int> o(pos.size()); for (int i = 0; i < (int)o.size(); ++i) o[i] = i; // RTL runs are not stored left to right
            std::stable_sort(o.begin(), o.end(), [&](int p, int q) { return pos[p].x() < pos[q].x(); });
            for (size_t j = 0; j < o.size(); ++j) if (int i = o[j]; idx[i] < (int)a.size()) a[idx[i]] += j + 1 < o.size() ? pos[o[j + 1]].x() - pos[i].x() : adv[i].x();
        }
        QTextBoundaryFinder f(QTextBoundaryFinder::Grapheme, tl.text());
        for (int i = 0; i != -1 && i < (int)a.size(); i = f.toNextBoundary()) if (a[i] == 0) { float x, y; if (box(l, i, x, y)) a[i] = std::fabs(x - y); }
        return a;
    }
    // Leading and trailing edge of one cluster. The only query that is right for RTL text in a fallback font:
    // stringIndexes() maps such a run to its first character, and cursorToX is wrong at the start of an RTL line.
    static bool box(const QTextLine& l, int p, float& lead, float& trail) {
        float lo = 1e9, hi = -1e9; bool rtl = false;
        for (auto& g : l.glyphRuns(p, 1, QTextLayout::RetrieveAll)) { auto ad = g.rawFont().advancesForGlyphIndexes(g.glyphIndexes(), QRawFont::UseDesignMetrics); auto ps = g.positions(); rtl = g.isRightToLeft();
            for (int k = 0; k < ps.size(); ++k) lo = std::min<float>(lo, ps[k].x()), hi = std::max<float>(hi, ps[k].x() + ad[k].x()); }
        if (hi < lo) return false;
        lead = rtl ? hi : lo; trail = rtl ? lo : hi; return true;
    }
    std::vector<float> carets(int i) override {
        auto l = tl.lineAt(i); std::vector<float> x; float a = 0, t = 0;
        for (int k = 0; k < l.textLength(); ++k) { float b2, t2; if (box(l, l.textStart() + k, b2, t2)) { a = b2; t = t2; x.push_back(a); } else x.push_back(t); }
        x.push_back(t); return x;
    }
    std::vector<Line> lines(const std::vector<int>& lens) override {
        std::vector<Line> out;
        // setNumColumns counts grapheme clusters, not UTF-16 units
        std::vector<int> cl; { QTextBoundaryFinder f(QTextBoundaryFinder::Grapheme, tl.text()); int p = 0; for (int n : lens) { int e = p + n, c = 0; while (p < e) { p = f.toNextBoundary(); ++c; } cl.push_back(c); } }
        tl.beginLayout(); qreal y = 0;
        for (int n : cl) { auto l = tl.createLine(); if (!l.isValid()) break; l.setNumColumns(n); l.setPosition({0, y}); y += l.ascent() + l.descent(); }
        tl.endLayout();
        for (int i = 0; i < tl.lineCount(); ++i) {
            auto l = tl.lineAt(i); Line L; L.start = l.textStart(); L.len = l.textLength(); L.ascent = l.ascent(); L.descent = l.descent(); L.width = l.naturalTextWidth();
            for (auto& g : l.glyphRuns()) {
                auto rf = g.rawFont(); GlyphRun r; r.font = {rf.familyName().toStdString(), rf.styleName().toStdString(), float(rf.pixelSize())};
                auto gi = g.glyphIndexes(); auto ps = g.positions(); r.glyphs.assign(gi.begin(), gi.end());
                for (auto& p : ps) { r.x.push_back(p.x()); r.y.push_back(p.y() - l.y() - l.ascent()); }
                L.runs.push_back(std::move(r));
            }
            out.push_back(std::move(L));
        }
        return out;
    }
};
struct QtShaper : TextShaper {
    std::unique_ptr<Paragraph> shape(const std::u16string& t, const std::vector<StyleRun>& r) override { return std::make_unique<QtParagraph>(t, r); }
    Boundaries boundaries(const std::u16string& t) override {
        Boundaries b; b.grapheme.assign(t.size() + 1, 0); b.lineBreak.assign(t.size() + 1, 0); auto s = qs(t);
        for (auto [ty, v] : {std::pair{QTextBoundaryFinder::Grapheme, &b.grapheme}, {QTextBoundaryFinder::Line, &b.lineBreak}}) {
            QTextBoundaryFinder f(ty, s); for (qsizetype p = 0; p != -1; p = f.toNextBoundary()) (*v)[p] = 1; }
        return b;
    }
};
// ---- "engine" side: no Qt types below until the painter ----
std::vector<int> breakLines(const std::u16string& t, const std::vector<float>& adv, const Boundaries& b, float width) {
    std::vector<int> out; int start = 0, n = t.size();
    while (start < n) {
        float w = 0; int last = -1, i = start, lastG = start;
        for (; i < n; ++i) { if (i > start && b.lineBreak[i]) last = i; if (i > start && b.grapheme[i]) lastG = i;
            w += adv[i]; if (w > width && t[i] != u' ') break; }
        int end = i == n ? n : last > start ? last : std::max(lastG, start + 1);
        out.push_back(end - start); start = end;
    }
    return out;
}
int hitTest(const Line& l, const Boundaries& b, float x) {
    int best = l.start; float d = 1e9;
    for (int i = 0; i <= l.len; ++i) if (b.grapheme[l.start + i]) { float e = std::fabs(l.caretX[i] - x); if (e < d) { d = e; best = l.start + i; } }
    return best;
}
// ---- painter: resolves FontKey to its own QRawFont on the GUI thread ----
QRawFont resolve(const FontKey& k) {
    static std::vector<std::pair<FontKey, QRawFont>> cache;
    for (auto& [a, f] : cache) if (a == k) return f;
    cache.push_back({k, QRawFont::fromFont(toFont(k))}); return cache.back().second;
}
void paint(QPainter& p, const std::vector<Line>& ls, QPointF o) {
    for (auto& l : ls) { for (auto& r : l.runs) { QGlyphRun g; g.setRawFont(resolve(r.font)); QList<quint32> gi(r.glyphs.begin(), r.glyphs.end()); QList<QPointF> ps;
            for (size_t i = 0; i < r.x.size(); ++i) ps << QPointF(r.x[i], r.y[i] + l.ascent); g.setGlyphIndexes(gi); g.setPositions(ps); p.drawGlyphRun(o, g); }
        o.ry() += l.ascent + l.descent; }
}
struct Doc { std::u16string text; std::vector<StyleRun> runs; };
// caretAt: offset whose line needs caret stops; -1 means all lines
std::vector<Line> layout(TextShaper& s, const Doc& d, float w, Boundaries& b, int caretAt = -1) {
    auto p = s.shape(d.text, d.runs); b = s.boundaries(d.text); auto ls = p->lines(breakLines(d.text, p->advances(), b, w));
    for (size_t i = 0; i < ls.size(); ++i) if (caretAt < 0 || (caretAt >= ls[i].start && caretAt <= ls[i].start + ls[i].len)) ls[i].caretX = p->carets(i);
    return ls; }

struct Canvas : QWidget { // types into paragraph 0 of a page of paragraphs
    QtShaper s; std::vector<Doc> docs; std::vector<std::vector<Line>> ls; std::vector<Boundaries> bs; int caret = 0; double done = 0;
    static double now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    void relayout(int i) { ls[i] = ::layout(s, docs[i], 600, bs[i], i ? 0 : caret); }
    void keyPressEvent(QKeyEvent* e) override { auto t = e->text().toStdU16String(); docs[0].text.insert(caret, t); docs[0].runs.back().len += t.size(); caret += t.size(); relayout(0); repaint(); }
    void paintEvent(QPaintEvent*) override { QPainter p(this); p.fillRect(rect(), Qt::white); qreal y = 20; for (auto& l : ls) { paint(p, l, {20, y}); for (auto& x : l) y += x.ascent + x.descent; if (y > height()) break; } p.end(); done = now(); }
};
int main(int argc, char** argv) {
    QApplication app(argc, argv); QtShaper sh; int fails = 0; auto check = [&](bool ok, const char* n) { std::printf("%s  %s\n", ok ? "PASS" : "FAIL", n); fails += !ok; };
    Doc d; auto add = [&](const std::u16string& t, FontKey k) { d.runs.push_back({int(d.text.size()), int(t.size()), k}); d.text += t; };
    add(u"Mixed fonts: Helvetica, ", {"Helvetica", "", 22}); add(u"then Times italic, ", {"Times New Roman", "Italic", 26}); add(u"then Courier. ", {"Courier New", "", 20});
    add(u"Emoji \U0001F469\u200D\U0001F469\u200D\U0001F467 and \U0001F1EB\U0001F1F7, combining e\u0301. Hebrew \u05E9\u05DC\u05D5\u05DD \u05E2\u05D5\u05DC\u05DD 123 inside, Arabic \u0645\u0631\u062D\u0628\u0627 \u0628\u0627\u0644\u0639\u0627\u0644\u0645 and back to English text that wraps.", {"Helvetica", "", 22});
    Boundaries b; auto ls = layout(sh, d, 460, b);
    int total = 0; for (auto& l : ls) total += l.len; check(total == (int)d.text.size() && ls.size() > 2, "engine-chosen breaks cover the text");
    { auto p = sh.shape(d.text, d.runs); auto want = breakLines(d.text, p->advances(), b, 460); bool same = want.size() == ls.size(); for (size_t i = 0; same && i < ls.size(); ++i) same = want[i] == ls[i].len; check(same, "the shaper honours exactly the breaks the engine chose"); }
    bool fits = true; for (auto& l : ls) { int e = l.len; while (e && d.text[l.start + e - 1] == u' ') --e; float lo = 1e9, hi = -1e9; for (int i = 0; i <= e; ++i) lo = std::min(lo, l.caretX[i]), hi = std::max(hi, l.caretX[i]); if (hi - lo > 461) fits = false; } check(fits, "every line fits the width we asked for");
    int amb = 0, wrap = 0, bad = 0, n = 0; for (auto& l : ls) for (int i = 0; i <= l.len; ++i) if (b.grapheme[l.start + i]) { ++n; int h = hitTest(l, b, l.caretX[i]); if (h != l.start + i) { if (std::fabs(l.caretX[h - l.start] - l.caretX[i]) < .01f) { bool wrapSpace = i == l.len && d.text[l.start + i - 1] == u' '; ++(wrapSpace ? wrap : amb); } else ++bad; } }
    std::printf("      %d caret stops, %d at direction boundaries, %d at wrapped trailing spaces, %d wrong\n", n, amb, wrap, bad); check(bad == 0 && amb == 2 && wrap == (int)ls.size() - 1, "caret -> x -> hit-test round trip, no collapsed carets");
    size_t h1 = d.text.find(u"\u05E9"), h2 = d.text.find(u"\u05DD 1"); bool desc = false; for (auto& l : ls) if ((int)h1 >= l.start && (int)h2 < l.start + l.len) { desc = true; for (size_t i = h1; i < h2; ++i) desc &= l.caretX[i - l.start] > l.caretX[i + 1 - l.start]; } check(desc, "caret moves strictly leftwards through both Hebrew words");
    size_t fam = d.text.find(u"\U0001F469"); bool whole = b.grapheme[fam] && b.grapheme[fam + 8]; for (int i = 1; i < 8; ++i) whole &= !b.grapheme[fam + i]; check(whole, "family emoji is one caret step");
    // fidelity: glyphs through the interface vs Qt drawing the same layout
    auto img = [] { QImage i(1000, 500, QImage::Format_ARGB32_Premultiplied); i.setDevicePixelRatio(2); i.fill(Qt::white); return i; };
    QImage a = img(), q = img(), t = img(); { QPainter p(&a); paint(p, ls, {15, 15}); }
    { QtParagraph qp(d.text, d.runs); std::vector<int> lens; for (auto& l : ls) lens.push_back(l.len); qp.lines(lens); QPainter p(&q); qp.tl.draw(&p, {15, 15}); }
    std::vector<int> rows(10); int diff = 0; for (int y = 0; y < a.height(); ++y) for (int x = 0; x < a.width(); ++x) { auto c = a.pixelColor(x, y), e = q.pixelColor(x, y); if (std::abs(c.lightness() - e.lightness()) > 40) ++diff, ++rows[y / 50]; }
    std::printf("      diff per 50px band:"); for (int v : rows) std::printf(" %d", v); puts("");
    std::printf("      %d of %d pixels differ from QTextLayout::draw\n", diff, a.width() * a.height()); check(diff < 200, "glyphs through the interface match Qt's own drawing");
    std::vector<Line> bg; Boundaries bb; std::thread([&] { bg = layout(sh, d, 460, bb); }).join(); { QPainter p(&t); paint(p, bg, {15, 15}); } check(t == a, "shaped on a worker thread, painted on the GUI thread: identical");
    { QPainter p(&a); p.setPen(QPen(Qt::red, 1)); size_t c = d.text.find(u"\u05E2"); qreal y = 15; for (auto& l : ls) { if ((int)c >= l.start && (int)c < l.start + l.len) p.drawLine(QPointF(15 + l.caretX[c - l.start], y), QPointF(15 + l.caretX[c - l.start], y + l.ascent + l.descent)); y += l.ascent + l.descent; } }
    q.save("qt.png");
    { auto p = sh.shape(d.text, d.runs); auto adv = p->advances(); for (auto& l : ls) { float w = 0, lo = 1e9, hi = -1e9; int e = l.len; while (e && d.text[l.start + e - 1] == u' ') --e; for (int i = 0; i < e; ++i) w += adv[l.start + i]; for (int i = 0; i <= e; ++i) lo = std::min(lo, l.caretX[i]), hi = std::max(hi, l.caretX[i]); std::printf("      line %d+%d: my advances %.1f, caret extent %.1f\n", l.start, l.len, w, hi - lo); } }
    a.save("shaping.png"); std::printf("      fonts used:"); for (auto& l : ls) for (auto& r : l.runs) std::printf(" [%s %s]", r.font.family.c_str(), r.font.style.c_str()); puts("");
    // keystroke: event -> edit -> shape paragraph -> break -> repaint whole page, synchronous
    for (int len : {400, 2000, 10000}) {
        Canvas c; c.resize(700, 900); std::u16string w; while ((int)w.size() < len) w += u"The quick brown fox jumps over the lazy dog, \u05E9\u05DC\u05D5\u05DD again. ";
        for (int i = 0; i < 12; ++i) { auto x = i ? w.substr(0, 400) : w; c.docs.push_back({x, {{0, int(x.size()), {"Helvetica", "", 15}}}}); } c.ls.resize(12); c.bs.resize(12); for (int i = 0; i < 12; ++i) c.relayout(i);
        c.caret = len / 2; c.show(); QElapsedTimer et; et.start(); while (et.elapsed() < 300) app.processEvents();
        std::vector<double> ms; for (int i = 0; i < 400; ++i) { QKeyEvent k(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, i % 6 ? "a" : " "); double t0 = Canvas::now(); app.sendEvent(&c, &k); ms.push_back(c.done - t0); app.processEvents(); }
        std::sort(ms.begin(), ms.end()); std::printf("KEY   paragraph %5d chars: p50 %.2f ms  p95 %.2f ms  max %.2f ms\n", len, ms[200], ms[380], ms.back());
    }
    std::printf("%d failed\n", fails); return fails;
}

// THROWAWAY SPIKE. Qt-free shaping interface: the engine breaks lines, the shaper measures and places glyphs.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
struct FontKey { std::string family, style; float px = 16; bool operator==(const FontKey&) const = default; };
struct StyleRun { int start, len; FontKey font; };
struct GlyphRun { FontKey font; std::vector<uint32_t> glyphs; std::vector<float> x, y; };
struct Line { int start = 0, len = 0; float ascent = 0, descent = 0, width = 0; std::vector<GlyphRun> runs; std::vector<float> caretX; };
struct Paragraph {                      // one shaped paragraph
    virtual ~Paragraph() = default;
    virtual std::vector<float> advances() = 0;   // logical width per UTF-16 unit
    virtual std::vector<float> carets(int line) = 0; // caret x per offset; on demand, after lines()
    virtual std::vector<Line> lines(const std::vector<int>& lengths) = 0;
};
struct Boundaries { std::vector<char> grapheme, lineBreak; };
struct TextShaper {
    virtual ~TextShaper() = default;
    virtual std::unique_ptr<Paragraph> shape(const std::u16string&, const std::vector<StyleRun>&) = 0;
    virtual Boundaries boundaries(const std::u16string&) = 0;
};

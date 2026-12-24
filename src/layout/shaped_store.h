#pragma once

#include "layout/text_shaper.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace de {

// Remembered results of TextShaper::shape(), for shapers of one kind on any threads (docs/SPEC.md 7.10). It
// holds two generations, as RowStore does. Its mutex is held only to look something up or to put it in.
class ShapedStore {
public:
    static constexpr std::size_t defaultBytes = std::size_t{16} << 20U; // in each generation, estimated

    explicit ShapedStore(std::size_t maxBytes = defaultBytes) : maxBytes_(maxBytes) {}

    // What the shaper makes of this, or has made before.
    Ref<ShapedText> get(TextShaper& shaper, std::u16string_view text, std::span<const StyledSpan> spans,
                        Direction base);
    std::size_t bytes() const; // an estimate, of both generations

private:
    struct Entry {
        std::u16string text;
        std::vector<StyledSpan> spans;
        Direction base = Direction::LeftToRight;
        Ref<ShapedText> shaped;
        std::size_t bytes = 0;
    };
    // By a hash of the text and its fonts. Of two with the same one, the later one stays.
    using Entries = std::unordered_map<std::size_t, Ref<Entry>>;
    void insert(std::size_t key, Ref<Entry> entry, Entries& gone); // with the mutex held

    mutable std::mutex mutex_; // of the next four
    Entries newer_, older_;
    std::size_t newerBytes_ = 0, olderBytes_ = 0;
    const std::size_t maxBytes_;
};

// A shaper that asks the store first. Both, and the shaper behind it, must outlive it.
class RememberingShaper final : public TextShaper {
public:
    RememberingShaper(TextShaper& shaper, ShapedStore& store) : shaper_(shaper), store_(store) {}

    Ref<ShapedText> shape(std::u16string_view text, std::span<const StyledSpan> spans,
                          Direction base) override {
        return store_.get(shaper_, text, spans, base);
    }
    std::span<const Cluster> clusters(const ShapedText& text) const override {
        return shaper_.clusters(text);
    }
    LineGlyphs line(const ShapedText& text, std::uint32_t begin, std::uint32_t end) override {
        return shaper_.line(text, begin, end);
    }
    // The last answer is remembered: in a table, one paragraph after another asks for the same font.
    FontMetrics metrics(const FontRequest& font) override {
        if (!font_ || *font_ != font) {
            metrics_ = shaper_.metrics(font);
            font_ = font;
        }
        return metrics_;
    }

private:
    TextShaper& shaper_;
    ShapedStore& store_;
    std::optional<FontRequest> font_;
    FontMetrics metrics_;
};

} // namespace de

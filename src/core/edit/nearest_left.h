#pragma once

#include "core/model/anchors.h"

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace de {

// Internal to src/core, shared by the steps and by resolving tracked changes, which have to agree: where
// positions in paragraphs that go are afterwards. That is the end of the nearest paragraph before that is
// left, or else the start of the nearest one after, among those in the same cell, Wrapper or FieldBlock. Only
// if none is left there, the list of blocks around that counts, and so on up to the story. So no position
// crosses an edge that no join crosses (SPEC 5.5) without need, and positions keep their order.
//
// Is told of all paragraphs in reading order, each after at() with how many cells and containers it is in, as
// walk() counts them. The cells and containers themselves have to be told of with at() too.
class NearestLeft {
public:
    // `before`: the end of a paragraph that is left before all of these, in the same list as the outermost.
    explicit NearestLeft(std::optional<Position> before = {})
        : last_(before.value_or(Position{})), count_(before ? 1 : 0) {}

    void at(std::size_t depth) {
        while (starts_.size() > depth + 1) {
            starts_.pop_back();
            if (hasBefore())
                settle(last_);
        }
        starts_.resize(depth + 1, count_);
    }
    // Whether a paragraph is left before this place in the same cell or container.
    bool hasBefore() const { return count_ > starts_.back(); }
    void left(Position start, Position end) {
        settle(start);
        last_ = end;
        ++count_;
        current_.reset();
    }
    // Returns the index of its place in what take() gives. Neighbours share one.
    std::size_t gone() {
        std::optional<std::size_t>& shared = hasBefore() ? current_ : waiting_;
        if (!shared) {
            shared = places_.size();
            places_.push_back(last_);
        }
        return *shared;
    }
    // `otherwise`: the place if nothing is left.
    std::vector<Position> take(Position otherwise) {
        at(0);
        settle(otherwise);
        return std::move(places_);
    }

private:
    // The place that is not known yet is this.
    void settle(Position place) {
        if (const std::optional<std::size_t> index = std::exchange(waiting_, std::nullopt))
            places_[*index] = place;
    }

    std::vector<Position> places_;
    Position last_;                                // the end of the last one that is left
    std::size_t count_;                            // of those that are left so far
    std::vector<std::size_t> starts_{0};           // that count at the start of each open list of blocks
    std::optional<std::size_t> current_, waiting_; // places: `last_`, and one that is not known yet
};

} // namespace de

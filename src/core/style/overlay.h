#pragma once

#include "core/model/properties.h"

#include <vector>

namespace de {

// Puts every value that `top` has over `base`. `unknown` is left alone: effective properties carry none.
void overlay(RunProps& base, const RunProps& top);
void overlay(ParagraphProps& base, const ParagraphProps& top); // tab stops merge by position
void overlay(TableProps& base, const TableProps& top);
void overlay(RowProps& base, const RowProps& top);
void overlay(CellProps& base, const CellProps& top);

// These tab stops with others put among them, by position and in its order. Those that clear one stay.
std::vector<TabStop> withTabStops(const std::vector<TabStop>& stops, const std::vector<TabStop>& others);

// Empties every value of `base` in which `other` differs. `unknown` is left alone.
void keepCommon(RunProps& base, const RunProps& other);
void keepCommon(ParagraphProps& base, const ParagraphProps& other);
void keepCommon(RowProps& base, const RowProps& other);
void keepCommon(CellProps& base, const CellProps& other);
void keepCommon(SectionProps& base, const SectionProps& other); // but not headers, footers, notes

// Empties every value of `base` that `other` has as well. `unknown` is left alone.
void keepDifferent(RunProps& base, const RunProps& other);

} // namespace de

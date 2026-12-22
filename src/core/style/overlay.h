#pragma once

#include "core/model/properties.h"

namespace de {

// Puts every value that `top` has over `base`. `unknown` is left alone: effective properties carry none.
void overlay(RunProps& base, const RunProps& top);
void overlay(ParagraphProps& base, const ParagraphProps& top); // tab stops merge by position
void overlay(TableProps& base, const TableProps& top);
void overlay(RowProps& base, const RowProps& top);
void overlay(CellProps& base, const CellProps& top);

} // namespace de

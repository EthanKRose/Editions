#pragma once

#include "core/base/result.h"
#include "core/edit/editor.h"
#include "core/style/stylesheet.h"

namespace de {

// The paragraph and character styles of a document (SPEC 4.4, 5.5). None of this is tracked (SPEC 6.4), and
// the selection stays. See text.h for what holds for all commands.
//
// All refuse a name that is empty or that another style has, whatever its case; a style to be based on that
// is not there, is of another kind or is based on this one, or with which a chain gets longer than
// DocumentLimits allows; and a next style that is no paragraph style. Next styles may go in a circle. What
// one would refuse stays allowed where it is not changed: files have it.

// Adds a style with this kind, name, look and place among the others. It gets an ID of its own and counts as
// made by the user. applyStyle() gives it to text: StyleSheet::styles has it as the last one.
Result<Transaction> createStyle(const EditContext& context, const Style& style);

// Gives the style with the ID of `style` its name, look, `basedOn`, `next`, `hidden`, `quickStyle` and
// `priority`. Everything else stays. One that is not custom is built in and keeps its name.
Result<Transaction> changeStyle(const EditContext& context, const Style& style);

// Takes a custom style away. What refers to it, in all stories and in the old formatting of tracked changes
// too, refers to the style it is based on, or to none if there is no such: text, paragraphs and other styles.
Result<Transaction> deleteStyle(const EditContext& context, const StyleId& style);

} // namespace de

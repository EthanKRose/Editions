#pragma once

#include "core/model/inline.h"
#include "core/model/properties.h"
#include "core/style/numbering.h"
#include "core/style/stylesheet.h"

#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <string_view>

namespace de {

// The names of WordprocessingML that stand for something in the model: for the reader, and in the other
// direction for the writer.

inline constexpr std::string_view wordUri = "http://schemas.openxmlformats.org/wordprocessingml/2006/main";
inline constexpr std::string_view relationshipUri =
    "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
inline constexpr std::string_view officeUri = "urn:schemas-microsoft-com:office:office"; // of older drawings
inline constexpr std::string_view drawingUri = "http://schemas.openxmlformats.org/drawingml/2006/main";
inline constexpr std::string_view word2010Uri = "http://schemas.microsoft.com/office/word/2010/wordml";
inline constexpr std::string_view dateUtcUri =
    "http://schemas.microsoft.com/office/word/2023/wordml/word16du";
inline constexpr std::string_view word2012Uri = "http://schemas.microsoft.com/office/word/2012/wordml";
inline constexpr std::string_view commentIdsUri = "http://schemas.microsoft.com/office/word/2016/wordml/cid";
inline constexpr std::string_view commentsExtensibleUri =
    "http://schemas.microsoft.com/office/word/2018/wordml/cex";
inline constexpr std::string_view compatibilityNamespace =
    "http://schemas.openxmlformats.org/markup-compatibility/2006";

template <class T> struct ValueName {
    std::string_view name;
    T value;
};

// The names of the values of one attribute. If several stand for one value, a writer takes the first.
template <class T> struct ValueNames {
    std::span<const ValueName<T>> names;
    std::optional<T> nearest{}; // for a name that is not listed. Empty: such a one says nothing to us

    std::optional<T> find(std::string_view name) const {
        const auto found = std::ranges::find(names, name, &ValueName<T>::name);
        return found == names.end() ? std::nullopt : std::optional<T>(found->value);
    }
};

inline constexpr std::array underlineList{ValueName<UnderlineStyle>{"none", UnderlineStyle::None},
                                          ValueName<UnderlineStyle>{"single", UnderlineStyle::Single},
                                          ValueName<UnderlineStyle>{"words", UnderlineStyle::Words},
                                          ValueName<UnderlineStyle>{"double", UnderlineStyle::Double},
                                          ValueName<UnderlineStyle>{"thick", UnderlineStyle::Thick},
                                          ValueName<UnderlineStyle>{"dotted", UnderlineStyle::Dotted},
                                          ValueName<UnderlineStyle>{"dash", UnderlineStyle::Dashed},
                                          ValueName<UnderlineStyle>{"dotDash", UnderlineStyle::DotDash},
                                          ValueName<UnderlineStyle>{"wave", UnderlineStyle::Wave}};
inline constexpr ValueNames<UnderlineStyle> underlineNames{underlineList, UnderlineStyle::Single};

inline constexpr std::array highlightList{ValueName<Highlight>{"none", Highlight::None},
                                          ValueName<Highlight>{"black", Highlight::Black},
                                          ValueName<Highlight>{"blue", Highlight::Blue},
                                          ValueName<Highlight>{"cyan", Highlight::Cyan},
                                          ValueName<Highlight>{"green", Highlight::Green},
                                          ValueName<Highlight>{"magenta", Highlight::Magenta},
                                          ValueName<Highlight>{"red", Highlight::Red},
                                          ValueName<Highlight>{"yellow", Highlight::Yellow},
                                          ValueName<Highlight>{"white", Highlight::White},
                                          ValueName<Highlight>{"darkBlue", Highlight::DarkBlue},
                                          ValueName<Highlight>{"darkCyan", Highlight::DarkCyan},
                                          ValueName<Highlight>{"darkGreen", Highlight::DarkGreen},
                                          ValueName<Highlight>{"darkMagenta", Highlight::DarkMagenta},
                                          ValueName<Highlight>{"darkRed", Highlight::DarkRed},
                                          ValueName<Highlight>{"darkYellow", Highlight::DarkYellow},
                                          ValueName<Highlight>{"darkGray", Highlight::DarkGray},
                                          ValueName<Highlight>{"lightGray", Highlight::LightGray}};
inline constexpr ValueNames<Highlight> highlightNames{highlightList};

inline constexpr std::array verticalPositionList{
    ValueName<VerticalPosition>{"baseline", VerticalPosition::Baseline},
    ValueName<VerticalPosition>{"superscript", VerticalPosition::Superscript},
    ValueName<VerticalPosition>{"subscript", VerticalPosition::Subscript}};
inline constexpr ValueNames<VerticalPosition> verticalPositionNames{verticalPositionList};

// "left" is where a line begins, also in a paragraph from right to left. Newer files say "start".
inline constexpr std::array alignmentList{ValueName<Alignment>{"left", Alignment::Start},
                                          ValueName<Alignment>{"start", Alignment::Start},
                                          ValueName<Alignment>{"center", Alignment::Center},
                                          ValueName<Alignment>{"right", Alignment::End},
                                          ValueName<Alignment>{"end", Alignment::End},
                                          ValueName<Alignment>{"both", Alignment::Justify},
                                          ValueName<Alignment>{"distribute", Alignment::Distribute}};
inline constexpr ValueNames<Alignment> alignmentNames{alignmentList, Alignment::Justify};

inline constexpr std::array lineRuleList{ValueName<LineSpacingRule>{"auto", LineSpacingRule::Multiple},
                                         ValueName<LineSpacingRule>{"atLeast", LineSpacingRule::AtLeast},
                                         ValueName<LineSpacingRule>{"exact", LineSpacingRule::Exactly}};
inline constexpr ValueNames<LineSpacingRule> lineRuleNames{lineRuleList};

inline constexpr std::array tabKindList{
    ValueName<TabKind>{"left", TabKind::Start},    ValueName<TabKind>{"start", TabKind::Start},
    ValueName<TabKind>{"center", TabKind::Center}, ValueName<TabKind>{"right", TabKind::End},
    ValueName<TabKind>{"end", TabKind::End},       ValueName<TabKind>{"decimal", TabKind::Decimal},
    ValueName<TabKind>{"bar", TabKind::Bar},       ValueName<TabKind>{"clear", TabKind::Clear},
    ValueName<TabKind>{"num", TabKind::Start}}; // the tab of a list in older files, which is the same
inline constexpr ValueNames<TabKind> tabKindNames{tabKindList, TabKind::Start};

inline constexpr std::array tabLeaderList{ValueName<TabLeader>{"none", TabLeader::None},
                                          ValueName<TabLeader>{"dot", TabLeader::Dot},
                                          ValueName<TabLeader>{"hyphen", TabLeader::Hyphen},
                                          ValueName<TabLeader>{"underscore", TabLeader::Underscore},
                                          ValueName<TabLeader>{"middleDot", TabLeader::MiddleDot},
                                          ValueName<TabLeader>{"heavy", TabLeader::Heavy}};
inline constexpr ValueNames<TabLeader> tabLeaderNames{tabLeaderList};

inline constexpr std::array borderStyleList{ValueName<BorderStyle>{"none", BorderStyle::None},
                                            ValueName<BorderStyle>{"nil", BorderStyle::None},
                                            ValueName<BorderStyle>{"single", BorderStyle::Single},
                                            ValueName<BorderStyle>{"thick", BorderStyle::Thick},
                                            ValueName<BorderStyle>{"double", BorderStyle::Double},
                                            ValueName<BorderStyle>{"triple", BorderStyle::Triple},
                                            ValueName<BorderStyle>{"dotted", BorderStyle::Dotted},
                                            ValueName<BorderStyle>{"dashed", BorderStyle::Dashed},
                                            ValueName<BorderStyle>{"dotDash", BorderStyle::DotDash},
                                            ValueName<BorderStyle>{"dotDotDash", BorderStyle::DotDotDash},
                                            ValueName<BorderStyle>{"wave", BorderStyle::Wave}};
inline constexpr ValueNames<BorderStyle> borderStyleNames{borderStyleList, BorderStyle::Single};

inline constexpr std::array numberFormatList{
    ValueName<NumberFormat>{"decimal", NumberFormat::Decimal},
    ValueName<NumberFormat>{"decimalZero", NumberFormat::DecimalZero},
    ValueName<NumberFormat>{"lowerLetter", NumberFormat::LowerLetter},
    ValueName<NumberFormat>{"upperLetter", NumberFormat::UpperLetter},
    ValueName<NumberFormat>{"lowerRoman", NumberFormat::LowerRoman},
    ValueName<NumberFormat>{"upperRoman", NumberFormat::UpperRoman},
    ValueName<NumberFormat>{"ordinal", NumberFormat::Ordinal},
    ValueName<NumberFormat>{"cardinalText", NumberFormat::CardinalText},
    ValueName<NumberFormat>{"ordinalText", NumberFormat::OrdinalText},
    ValueName<NumberFormat>{"bullet", NumberFormat::Bullet},
    ValueName<NumberFormat>{"none", NumberFormat::None}};
inline constexpr ValueNames<NumberFormat> numberFormatNames{numberFormatList, NumberFormat::Decimal};

inline constexpr std::array widthKindList{
    ValueName<WidthKind>{"auto", WidthKind::Auto}, ValueName<WidthKind>{"nil", WidthKind::None},
    ValueName<WidthKind>{"dxa", WidthKind::Length}, ValueName<WidthKind>{"pct", WidthKind::Percent}};
inline constexpr ValueNames<WidthKind> widthKindNames{widthKindList};

inline constexpr std::array heightRuleList{ValueName<HeightRule>{"auto", HeightRule::Auto},
                                           ValueName<HeightRule>{"atLeast", HeightRule::AtLeast},
                                           ValueName<HeightRule>{"exact", HeightRule::Exactly}};
inline constexpr ValueNames<HeightRule> heightRuleNames{heightRuleList};

inline constexpr std::array verticalAlignmentList{
    ValueName<VerticalAlignment>{"top", VerticalAlignment::Top},
    ValueName<VerticalAlignment>{"center", VerticalAlignment::Center},
    ValueName<VerticalAlignment>{"bottom", VerticalAlignment::Bottom}};
inline constexpr ValueNames<VerticalAlignment> verticalAlignmentNames{verticalAlignmentList,
                                                                      VerticalAlignment::Top};

inline constexpr std::array sectionStartList{ValueName<SectionStart>{"nextPage", SectionStart::NextPage},
                                             ValueName<SectionStart>{"continuous", SectionStart::Continuous},
                                             ValueName<SectionStart>{"evenPage", SectionStart::EvenPage},
                                             ValueName<SectionStart>{"oddPage", SectionStart::OddPage}};
inline constexpr ValueNames<SectionStart> sectionStartNames{sectionStartList, SectionStart::NextPage};

inline constexpr std::array noteRestartList{ValueName<NoteRestart>{"continuous", NoteRestart::Never},
                                            ValueName<NoteRestart>{"eachSect", NoteRestart::EachSection},
                                            ValueName<NoteRestart>{"eachPage", NoteRestart::EachPage}};
inline constexpr ValueNames<NoteRestart> noteRestartNames{noteRestartList};

inline constexpr std::array styleKindList{ValueName<StyleKind>{"paragraph", StyleKind::Paragraph},
                                          ValueName<StyleKind>{"character", StyleKind::Character},
                                          ValueName<StyleKind>{"table", StyleKind::Table},
                                          ValueName<StyleKind>{"numbering", StyleKind::Numbering}};
inline constexpr ValueNames<StyleKind> styleKindNames{styleKindList};

// "band1Horz" is the first of the rows that alternate.
inline constexpr std::array tablePartList{ValueName<TablePart>{"wholeTable", TablePart::WholeTable},
                                          ValueName<TablePart>{"firstRow", TablePart::FirstRow},
                                          ValueName<TablePart>{"lastRow", TablePart::LastRow},
                                          ValueName<TablePart>{"firstCol", TablePart::FirstColumn},
                                          ValueName<TablePart>{"lastCol", TablePart::LastColumn},
                                          ValueName<TablePart>{"band1Vert", TablePart::OddColumns},
                                          ValueName<TablePart>{"band2Vert", TablePart::EvenColumns},
                                          ValueName<TablePart>{"band1Horz", TablePart::OddRows},
                                          ValueName<TablePart>{"band2Horz", TablePart::EvenRows},
                                          ValueName<TablePart>{"neCell", TablePart::TopRightCell},
                                          ValueName<TablePart>{"nwCell", TablePart::TopLeftCell},
                                          ValueName<TablePart>{"seCell", TablePart::BottomRightCell},
                                          ValueName<TablePart>{"swCell", TablePart::BottomLeftCell}};
inline constexpr ValueNames<TablePart> tablePartNames{tablePartList};

inline constexpr std::array labelSuffixList{ValueName<LabelSuffix>{"tab", LabelSuffix::Tab},
                                            ValueName<LabelSuffix>{"space", LabelSuffix::Space},
                                            ValueName<LabelSuffix>{"nothing", LabelSuffix::Nothing}};
inline constexpr ValueNames<LabelSuffix> labelSuffixNames{labelSuffixList};

inline constexpr std::string_view placeUri =
    "http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing";
inline constexpr std::string_view pictureUri = "http://schemas.openxmlformats.org/drawingml/2006/picture";

inline constexpr std::array originList{ValueName<FloatOrigin>{"page", FloatOrigin::Page},
                                       ValueName<FloatOrigin>{"margin", FloatOrigin::Margin},
                                       ValueName<FloatOrigin>{"column", FloatOrigin::Column},
                                       ValueName<FloatOrigin>{"paragraph", FloatOrigin::Paragraph},
                                       ValueName<FloatOrigin>{"line", FloatOrigin::Line},
                                       ValueName<FloatOrigin>{"character", FloatOrigin::Character}};
inline constexpr ValueNames<FloatOrigin> originNames{originList, FloatOrigin::Margin};

inline constexpr std::array sideList{
    ValueName<WrapSide>{"bothSides", WrapSide::Both}, ValueName<WrapSide>{"left", WrapSide::Left},
    ValueName<WrapSide>{"right", WrapSide::Right}, ValueName<WrapSide>{"largest", WrapSide::Largest}};
inline constexpr ValueNames<WrapSide> sideNames{sideList, WrapSide::Both};

} // namespace de

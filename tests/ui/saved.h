#pragma once

#include "app/dialog_fields.h"
#include "app/file_tools.h"
#include "core/derived/field_values.h"
#include "io/docx/prop_draft.h"
#include "support/docx_law.h"
#include "support/docx_out.h"
#include "ui/controls.h"

#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QPlainTextEdit>
#include <QRadioButton>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Whether what the actions make of a document is still there after it was saved and opened again.
namespace de::test {

// ---- Saving and opening ----

// Written, checked and read as the app does it. Empty if a step failed or something would be lost.
inline std::optional<Document> savedAndOpened(const Document& document) {
    static const FileTools tools;
    const auto fail = [](const std::string& why) {
        QTest::qFail(why.c_str(), __FILE__, __LINE__);
        return std::nullopt;
    };
    MemorySink sink;
    const auto report = tools.write(document, {computeFieldValues(document), u"Saved"}, sink, {});
    if (!report)
        return fail("not written: " + report.error().message);
    for (const std::string& line : linesOf(report.value()))
        return fail("the save tells of a loss: " + line);
    MemorySource source({sink.bytes().begin(), sink.bytes().end()});
    if (const auto right = tools.verify(document, {}, source, {}); !right)
        return fail("the check refuses it: " + right.error().message);
    auto again = tools.import(FileFormat::Docx, source, {}, {}, {});
    if (!again)
        return fail("not opened: " + again.error().message);
    for (const std::string& line : linesOf(again.value().report))
        // Until the page shows pictures beside the text, the reader says so of a file that has one. It is
        // no loss, and the comparison below checks that the picture is as it was.
        if (!line.starts_with("Preserved NotShown wp:anchor"))
            return fail("the opened file tells of a loss: " + line);
    return std::move(again).value().document;
}

// What a file says of the document: lengths are whole twentieths of a point, and nobody has counted the
// pixels of a picture.
class InFile {
public:
    static Document of(Document document) {
        docx_law::Changes changes;
        changes.paragraph = [](Paragraph& paragraph) {
            paragraph.props = whole(paragraph.props);
            paragraph.mark.sectionBreak = whole(paragraph.mark.sectionBreak);
            for (InlineObject& object : paragraph.objects)
                if (const auto* held = std::get_if<Ref<Image>>(&object)) {
                    Image image = **held;
                    image.pixelWidth = image.pixelHeight = 0;
                    object = ref(std::move(image));
                }
        };
        changes.table = [](Table& table) {
            for (Emu& width : table.grid)
                round(width);
            TableProps props = *table.props;
            round(props.width);
            table.props = ref(std::move(props));
        };
        changes.row = [](Row& row) {
            RowProps props = *row.props;
            round(props.height);
            row.props = ref(std::move(props));
        };
        changes.cell = [](Cell& cell) {
            CellProps props = *cell.props;
            round(props.width);
            cell.props = ref(std::move(props));
        };
        document = docx_law::changed(std::move(document), changes);
        document.finalSection = whole(document.finalSection);
        StyleSheet sheet = *document.styles;
        for (Ref<Style>& each : sheet.styles) {
            Style style = *each;
            style.paragraph = whole(style.paragraph);
            each = ref(std::move(style));
        }
        document.styles = ref(std::move(sheet));
        // A file says how the number at the start of a note looks; a new note leaves that to the writer.
        std::vector<Ref<Story>> stories;
        for (Ref<Story> each : *document.stories) {
            if (each->kind == StoryKind::Footnote && each->hasNumber && !each->numberLook) {
                Story note = *each;
                RunProps look; // the style for it, if the file has one, else raised
                for (const Ref<Style>& style : document.styles->styles)
                    if (style->kind == StyleKind::Character && toUtf8(style->name) == "footnote reference")
                        look.style = style->id;
                if (!look.style)
                    look.verticalPosition = VerticalPosition::Superscript;
                note.numberLook = ref(std::move(look));
                each = ref(std::move(note));
            }
            stories.push_back(std::move(each));
        }
        document.stories = ref(StoryMap(std::move(stories)));
        return document;
    }

private:
    static void round(Emu& length) { length = inUnits(length, emuPerTwip) * emuPerTwip; }
    static void round(std::optional<Emu>& length) {
        if (length)
            round(*length);
    }
    static void round(std::optional<TableWidth>& width) {
        if (width && width->kind == WidthKind::Length)
            round(width->value);
    }
    static Ref<ParagraphProps> whole(const Ref<ParagraphProps>& old) {
        ParagraphProps props = *old;
        for (auto* const each : {&props.indentStart, &props.indentEnd, &props.indentFirstLine,
                                 &props.spaceBefore, &props.spaceAfter})
            round(*each);
        if (props.lineSpacing && props.lineSpacing->rule != LineSpacingRule::Multiple)
            round(props.lineSpacing->value);
        if (props.tabs)
            for (TabStop& each : *props.tabs)
                round(each.position);
        return ref(std::move(props));
    }
    static Ref<SectionProps> whole(const Ref<SectionProps>& old) {
        if (!old)
            return old;
        SectionProps props = *old;
        for (auto* const each : {&props.pageWidth, &props.pageHeight, &props.marginTop, &props.marginBottom,
                                 &props.marginLeft, &props.marginRight, &props.marginHeader,
                                 &props.marginFooter, &props.gutter, &props.columnSpacing})
            round(*each);
        if (props.unequalColumns)
            for (Column& each : *props.unequalColumns) {
                round(each.width);
                round(each.spaceAfter);
            }
        return ref(std::move(props));
    }
};

inline void survivesASave(const Document& document) {
    const std::optional<Document> once = savedAndOpened(document);
    if (!once) // which has said why
        return;
    const std::string first =
        differenceOf(docx_law::canonical(InFile::of(document)), docx_law::canonical(*once));
    QVERIFY2(first.empty(), ("other after a save: " + first).c_str());
    const std::optional<Document> twice = savedAndOpened(*once);
    if (!twice)
        return;
    const std::string second =
        differenceOf(docx_law::canonical(*once, true), docx_law::canonical(*twice, true));
    QVERIFY2(second.empty(), ("other after the second save: " + second).c_str());
}

// ---- The settings of a dialog ----

struct Setting {
    QString name;
    QWidget* field = nullptr;
    std::function<void()> change;
};

// Each change that can be made to one field: every choice of a box, and another value elsewhere.
inline std::vector<Setting> settingsOf(QWidget& parent) {
    std::vector<Setting> result;
    for (QWidget* each : parent.findChildren<QWidget*>()) {
        const QString name = each->accessibleName();
        const auto add = [&](std::function<void()> change, const QString& value = {}) {
            result.push_back({value.isEmpty() ? name : name + ": " + value, each, std::move(change)});
        };
        if (auto* box = qobject_cast<QComboBox*>(each)) {
            if (box->isEditable())
                add([box] { box->setEditText("Other"); });
            for (int i = 0; i < box->count() && !box->isEditable(); ++i)
                // The last two only lead to another field or dialog.
                if (i != box->currentIndex() && box->itemText(i) != "Own size" &&
                    box->itemText(i) != "More Colors…")
                    add(
                        [box, i] {
                            box->setCurrentIndex(i);
                            Q_EMIT box->activated(i);
                        },
                        box->itemText(i));
        } else if (qobject_cast<QCheckBox*>(each) || qobject_cast<QRadioButton*>(each)) {
            add([each] { qobject_cast<QAbstractButton*>(each)->click(); });
        } else if (auto* number = qobject_cast<QAbstractSpinBox*>(each)) {
            add([number] { number->stepUp(); });
        } else if (auto* text = qobject_cast<QPlainTextEdit*>(each)) {
            add([text] { text->setPlainText("Other"); });
        } else if (qobject_cast<NumberField*>(each)) {
            add([each] { QTest::keyClick(each, Qt::Key_Up); });
        } else if (auto* line = qobject_cast<QLineEdit*>(each);
                   line && !qobject_cast<QComboBox*>(line->parent()) &&
                   !qobject_cast<QAbstractSpinBox*>(line->parent())) {
            add([line] { line->setText("Other"); });
        }
    }
    return result;
}

// Also what must be set so that this one can be, or means anything.
inline void change(QDialog& dialog, const Setting& setting) {
    const auto others = settingsOf(dialog);
    if (!setting.field->isEnabled())
        for (const Setting& each : settingsOf(*setting.field->parentWidget()))
            if (each.field->isEnabled() && !setting.field->isEnabled())
                each.change();
    QVERIFY2(setting.field->isEnabled(), qPrintable(setting.name));
    setting.change();
    for (const auto& [name, needed] :
         {std::pair{"Tab alignment", "Position"}, std::pair{"Leader", "Position"},
          std::pair{"Apply to", "Top margin"}, std::pair{"Apply to", "Number of columns"},
          std::pair{"Keep proportions", "Width"}})
        if (setting.field->accessibleName() == QLatin1String(name))
            for (const Setting& each : others)
                if (each.name == QLatin1String(needed))
                    each.change();
}

} // namespace de::test

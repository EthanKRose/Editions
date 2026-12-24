#include "app/dialog_fields.h"
#include "app/font_dialog.h"
#include "app/look_preview.h"
#include "app/number_text.h"
#include "app/paragraph_dialog.h"
#include "app/styles_dialog.h"
#include "core/commands/styles.h"
#include "ui/action_cases.h"
#include "ui/controls.h"

#include <QAbstractSpinBox>
#include <QAccessible>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QInputMethodEvent>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QTabBar>
#include <QTabWidget>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

void accept(QDialog& dialog) { QTest::keyClick(&dialog, Qt::Key_Return); }
void cancel(QDialog& dialog) { QTest::keyClick(&dialog, Qt::Key_Escape); }

// So many points in the unit of the fields for lengths.
QString inUnits(double points) {
    return numberText(static_cast<double>(fromPoints(points)) / usualUnit().emu);
}
bool isAbout(std::optional<Emu> length, double points) { // the fields have two places
    return length && std::abs(toPoints(*length) - points) < 0.4;
}

Document mixed() { return styledText({{"Title", u"one"}, {"", u"two words"}, {"", u"three"}}); }

} // namespace

class FormatDialogsTest : public WindowTest {
    Q_OBJECT

private slots:
    void numbersAreReadAsTyped() {
        for (const auto& [text, value] : std::vector<std::pair<const char*, double>>{{"1", 1},
                                                                                     {"1.5", 1.5},
                                                                                     {"1,5", 1.5},
                                                                                     {" -2 ", -2},
                                                                                     {".5", 0.5},
                                                                                     {"-,5", -0.5},
                                                                                     {"3.", 3},
                                                                                     {"1,25", 1.25},
                                                                                     {"1.125", 1.125}})
            QCOMPARE(numberFrom(text), std::optional(value));
        for (const char* bad : {"", "-", ".", "1,000.5", "1 000", "1,000", "12,345", "1e5", "0x10", "+1",
                                "--1", "abc", "1cm", "99999999999", "\u0661"})
            QVERIFY2(!numberFrom(QString::fromUtf8(bad)), bad);
        const QChar sign = QLocale::system().decimalPoint().front();
        QCOMPARE(numberText(12), QString("12"));
        QCOMPARE(numberText(10.5), QString("10") + sign + QChar('5'));
        QCOMPARE(numberText(-0.001), QString("0"));
        QCOMPARE(numberText(100), QString("100"));
        QCOMPARE(numberText(1234567), QString("1234567"));
    }

    // Some languages have a decimal sign that is neither a comma nor a point.
    void numbersThatAreWrittenCanBeRead() {
        for (const QLocale::Language language :
             {QLocale::English, QLocale::German, QLocale::Persian, QLocale::Arabic}) {
            const QLocale locale(language);
            for (const double value : {29.7, -2.54, 0.25, 12.0})
                QCOMPARE(numberFrom(numberText(value, locale), locale), std::optional(value));
            QCOMPARE(numberFrom("1.5", locale), std::optional(1.5));
            QVERIFY(!numberFrom("1,000", locale));
        }
        const QLocale persian(QLocale::Persian);
        QCOMPARE(persian.decimalPoint(), QString(QChar(0x066B))); // or this test shows nothing
        QCOMPARE(numberFrom(QString::fromUtf16(u"1\u066B250"), persian), std::optional(1.25));
        QVERIFY(!numberFrom(QString::fromUtf16(u"1\u066B5\u066B5"), persian));
    }

    // ---- Font ----

    void theFontDialogChangesOnlyWhatIsTouched() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        press(window, "selectAll");
        QVERIFY(inDialog<FontDialog>(window, "font", [&](FontDialog& dialog) {
            QCOMPARE(field<QLineEdit>(dialog, "Size").text(), QString()); // mixed
            QCOMPARE(field<QCheckBox>(dialog, "Bold").checkState(), Qt::PartiallyChecked);
            QCOMPARE(field<QCheckBox>(dialog, "Italic").checkState(), Qt::Unchecked);
            QCOMPARE(field<QComboBox>(dialog, "Font").currentText(), QString("Arial"));
            click(dialog, "Italic");
            choose(dialog, "Underline", "Double");
            choose(dialog, "Text color", "Red");
            choose(dialog, "Highlight", "Yellow");
            choose(dialog, "Position", "Superscript");
            click(dialog, "Small capitals");
            click(dialog, "Strikethrough");
            accept(dialog);
        }));
        for (const std::size_t index : {0U, 1U}) {
            const RunProps look = lookAt(window, index, 0);
            QCOMPARE(look.size, fromPoints(index == 0 ? 22 : 11));
            QCOMPARE(look.bold, index == 0);
            QVERIFY(look.italic == true && look.italicComplex == true && look.smallCaps == true &&
                    look.strike == true && look.caps == false);
            QCOMPARE(look.underline, (Underline{UnderlineStyle::Double, {}}));
            QCOMPARE(look.highlight, Highlight::Yellow);
            QCOMPARE(look.verticalPosition, VerticalPosition::Superscript);
            QCOMPARE(look.fontAscii, std::u16string(u"Arial"));
        }
        const RunProps& own = *paragraph(window, 1)->runs.at(0).props;
        QVERIFY(!own.fontAscii && !own.size && !own.bold && !own.caps && !own.language);
        press(window, "undo"); // one step
        QVERIFY(!window.session().editor().undoLabel());
        QCOMPARE(lookAt(window, 1, 0).italic, false);
    }

    void allOfTheFontDialogCanBeSet() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        press(window, "selectAll");
        QVERIFY(inDialog<FontDialog>(window, "font", [&](FontDialog& dialog) {
            fill(dialog, "Size", "10,5");
            click(dialog, "Bold");
            field<QComboBox>(dialog, "Font").setEditText("Courier New");
            click(dialog, "Small capitals");
            click(dialog, "All capitals"); // takes the place of the small ones
            QVERIFY(!field<QCheckBox>(dialog, "Small capitals").isChecked());
            accept(dialog);
        }));
        for (const std::size_t index : {0U, 1U}) {
            const RunProps look = lookAt(window, index, 0);
            QCOMPARE(look.size, fromPoints(10.5));
            QCOMPARE(look.sizeComplex, fromPoints(10.5));
            QVERIFY(look.bold == true && look.boldComplex == true && look.caps == true);
            QCOMPARE(look.smallCaps, false);
            QCOMPARE(look.fontComplex, std::u16string(u"Courier New"));
        }
    }

    void cancelLeavesNothingBehind_data() {
        QTest::addColumn<QString>("action");
        for (const char* each : {"font", "paragraph"})
            QTest::newRow(each) << each;
    }
    void cancelLeavesNothingBehind() {
        QFETCH(QString, action);
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        press(window, "selectAll");
        const Document before = window.session().editor().document();
        for (const bool isCancelled : {true, false}) // and OK without a change does nothing either
            QVERIFY(inDialog<QDialog>(window, action.toUtf8(), [&](QDialog& dialog) {
                if (isCancelled && action == "font")
                    click(dialog, "Italic");
                if (isCancelled && action == "paragraph")
                    click(dialog, "Keep with the next paragraph");
                isCancelled ? cancel(dialog) : accept(dialog);
            }));
        QVERIFY(!window.session().editor().isModified());
        QVERIFY(!window.session().editor().undoLabel());
        QVERIFY(window.session().editor().document() == before);
        QVERIFY(window.canvas().hasFocus());
    }

    void badNumbersAreRefused() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        click(window, at(2, 1));
        QVERIFY(inDialog<FontDialog>(window, "font", [&](FontDialog& dialog) {
            for (const char* bad : {"", "0", "-3", "abc", "99999", "12pt", "1,000.5"}) {
                fill(dialog, "Size", bad);
                accept(dialog);
                QVERIFY2(dialog.isVisible(), bad);
                QCOMPARE(field<QLabel>(dialog, "Problem").text(),
                         QString("Size must be a number from 1 to 1638."));
                QVERIFY(field<QLineEdit>(dialog, "Size").hasFocus());
            }
            fill(dialog, "Size", "12");
            QCOMPARE(field<QLabel>(dialog, "Problem").text(), QString());
            cancel(dialog);
        }));
        QVERIFY(inDialog<ParagraphDialog>(window, "paragraph", [&](ParagraphDialog& dialog) {
            fill(dialog, "Space before", "99999");
            field<QTabWidget>(dialog, "Parts").setCurrentIndex(2);
            accept(dialog);
            QVERIFY(dialog.isVisible());
            QCOMPARE(field<QTabWidget>(dialog, "Parts").currentIndex(), 0); // where the field is
            QVERIFY(field<QLineEdit>(dialog, "Space before").hasFocus());
            cancel(dialog);
        }));
        QVERIFY(!window.session().editor().isModified());
    }

    void withNothingSelectedTheFontIsForTheNextText() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        click(window, at(2, 3));
        QInputMethodEvent composing("ab", {});
        QCoreApplication::sendEvent(&window.canvas(), &composing);
        QVERIFY(inDialog<FontDialog>(window, "font", [&](FontDialog& dialog) {
            fill(dialog, "Size", "30");
            accept(dialog);
        }));
        QCOMPARE(paragraph(window, 1)->text, std::u16string(u"twoab words")); // what was composed is kept
        type(window, "x");
        QCOMPARE(paragraph(window, 1)->text, std::u16string(u"twoabx words"));
        QCOMPARE(lookAt(window, 1, 5).size, fromPoints(30));
        QCOMPARE(lookAt(window, 1, 4).size, fromPoints(11));
    }

    void aFontStaysThatIsNotInstalled() {
        Document document = mixed();
        StyleSheet sheet = *document.styles;
        RunProps look = *sheet.defaultRun;
        look.fontAscii = u"Nobody Has It";
        sheet.defaultRun = ref(look);
        document.styles = ref(sheet);
        MainWindow window(document);
        QVERIFY(isReady(window));
        press(window, "selectAll");
        QVERIFY(inDialog<FontDialog>(window, "font", [&](FontDialog& dialog) {
            QCOMPARE(field<QComboBox>(dialog, "Font").currentText(), QString("Nobody Has It"));
            click(dialog, "Italic");
            accept(dialog);
        }));
        QCOMPARE(lookAt(window, 1, 0).fontAscii, std::u16string(u"Nobody Has It"));
        QCOMPARE(lookAt(window, 1, 0).fontHighAnsi, std::u16string(u"Arial")); // not touched
    }

    // ---- Paragraph ----

    void theParagraphDialogChangesOnlyWhatIsTouched() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        press(window, "selectAll");
        QVERIFY(inDialog<ParagraphDialog>(window, "paragraph", [&](ParagraphDialog& dialog) {
            QCOMPARE(field<QCheckBox>(dialog, "Keep with the next paragraph").checkState(),
                     Qt::PartiallyChecked);
            choose(dialog, "Alignment", "Right");
            fill(dialog, "Indent before the text", inUnits(36));
            fill(dialog, "Indent of the first line", "-" + inUnits(18));
            fill(dialog, "Space after", "7.5");
            choose(dialog, "Line spacing", "Exactly");
            fill(dialog, "Line spacing value", "20");
            click(dialog, "Page break before");
            accept(dialog);
        }));
        for (const std::size_t index : {0U, 1U}) {
            const ParagraphProps look = propsAt(window, index);
            QCOMPARE(look.alignment, Alignment::End);
            QVERIFY(isAbout(look.indentStart, 36) && isAbout(look.indentFirstLine, -18));
            QCOMPARE(look.indentEnd, Emu{0});
            QCOMPARE(look.spaceAfter, fromPoints(7.5));
            QCOMPARE(look.lineSpacing, (LineSpacing{LineSpacingRule::Exactly, fromPoints(20)}));
            QCOMPARE(look.pageBreakBefore, true);
            QCOMPARE(look.keepWithNext, index == 0);
        }
        const ParagraphProps& own = *paragraph(window, 1)->props;
        QVERIFY(!own.spaceBefore && !own.tabs && !own.borderTop && !own.shading && !own.keepWithNext);
        press(window, "undo"); // one step, although the side is a command of its own
        QVERIFY(!window.session().editor().undoLabel());
    }

    void sidesCountFromTheDirection() {
        Document document = styledText({{"", u"one"}, {"", u"two"}});
        std::vector<Block> list(body(document).begin(), body(document).end());
        Paragraph hebrew = p(u"\u05d0\u05d1");
        hebrew.id = {2};
        hebrew.props = ref(only(&ParagraphProps::rightToLeft, true));
        list.at(1) = block(std::move(hebrew));
        MainWindow window(withBody(document, BlockList(list)));
        QVERIFY(isReady(window));
        press(window, "selectAll");
        QVERIFY(inDialog<ParagraphDialog>(window, "paragraph", [&](ParagraphDialog& dialog) {
            QCOMPARE(field<QComboBox>(dialog, "Alignment").currentIndex(), -1); // left and right
            choose(dialog, "Alignment", "Right");
            accept(dialog);
        }));
        QCOMPARE(propsAt(window, 0).alignment, Alignment::End);
        QCOMPARE(propsAt(window, 1).alignment, Alignment::Start);
    }

    void lineSpacingHasRules() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        press(window, "selectAll");
        QVERIFY(inDialog<ParagraphDialog>(window, "paragraph", [&](ParagraphDialog& dialog) {
            auto& value = field<QLineEdit>(dialog, "Line spacing value");
            QCOMPARE(value.text(), QString("1"));
            choose(dialog, "Line spacing", "At least");
            QCOMPARE(value.text(), QString("12")); // one point would be no use
            choose(dialog, "Line spacing", "Exactly");
            fill(dialog, "Line spacing value", "0"); // which would hide the text
            accept(dialog);
            QVERIFY(dialog.isVisible());
            choose(dialog, "Line spacing", "Multiple");
            QCOMPARE(value.text(), QString("1"));
            fill(dialog, "Line spacing value", "1.15");
            accept(dialog);
        }));
        QCOMPARE(propsAt(window, 1).lineSpacing, (LineSpacing{LineSpacingRule::Multiple, 276}));
    }

    void tabStops() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        press(window, "selectAll");
        QVERIFY(inDialog<ParagraphDialog>(window, "paragraph", [&](ParagraphDialog& dialog) {
            field<QTabWidget>(dialog, "Parts").setCurrentIndex(1);
            auto& list = field<QListWidget>(dialog, "Tab stops");
            fill(dialog, "Position", inUnits(72));
            click(dialog, "Set");
            fill(dialog, "Position", inUnits(144));
            choose(dialog, "Tab alignment", "Right");
            choose(dialog, "Leader", "Dots");
            click(dialog, "Set");
            QCOMPARE(list.count(), 2);
            fill(dialog, "Position", "x");
            click(dialog, "Set");
            QCOMPARE(list.count(), 2);
            QVERIFY(!field<QLabel>(dialog, "Problem").text().isEmpty());
            fill(dialog, "Position", inUnits(216)); // OK takes it along
            accept(dialog);
        }));
        for (const std::size_t index : {0U, 1U}) {
            const std::vector<TabStop> stops = propsAt(window, index).tabs.value_or(std::vector<TabStop>{});
            QCOMPARE(stops.size(), std::size_t{3});
            QVERIFY(isAbout(stops[0].position, 72) && isAbout(stops[1].position, 144) &&
                    isAbout(stops[2].position, 216));
            QCOMPARE(stops[1].kind, TabKind::End);
            QCOMPARE(stops[1].leader, TabLeader::Dot);
        }
        QVERIFY(inDialog<ParagraphDialog>(window, "paragraph", [&](ParagraphDialog& dialog) {
            field<QTabWidget>(dialog, "Parts").setCurrentIndex(1);
            auto& list = field<QListWidget>(dialog, "Tab stops");
            list.setCurrentRow(1);
            QCOMPARE(field<QComboBox>(dialog, "Tab alignment").currentText(), QString("Right"));
            click(dialog, "Remove");
            QCOMPARE(list.count(), 2);
            accept(dialog);
        }));
        QCOMPARE(propsAt(window, 0).tabs.value_or(std::vector<TabStop>{}).size(), std::size_t{2});
        QVERIFY(inDialog<ParagraphDialog>(window, "paragraph", [&](ParagraphDialog& dialog) {
            field<QTabWidget>(dialog, "Parts").setCurrentIndex(1);
            click(dialog, "Remove All");
            accept(dialog);
        }));
        QVERIFY(!paragraph(window, 0)->props->tabs);
    }

    void bordersAndShading() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        press(window, "selectAll");
        QVERIFY(inDialog<ParagraphDialog>(window, "paragraph", [&](ParagraphDialog& dialog) {
            field<QTabWidget>(dialog, "Parts").setCurrentIndex(2);
            QVERIFY(!field<QComboBox>(dialog, "Border style").isEnabled()); // of no line
            click(dialog, "Above");
            click(dialog, "Below");
            choose(dialog, "Border style", "Double");
            choose(dialog, "Border width", numberText(1.5) + " pt");
            choose(dialog, "Border color", "Blue");
            choose(dialog, "Shading", "Light Blue");
            accept(dialog);
        }));
        for (const std::size_t index : {0U, 1U}) {
            const ParagraphProps look = propsAt(window, index);
            const Border top = look.borderTop.value_or(Border{});
            QCOMPARE(top.style, BorderStyle::Double);
            QCOMPARE(top.eighthPoints, 12U);
            QVERIFY(!top.color.automatic);
            QCOMPARE(look.borderBottom, top);
            QCOMPARE(look.borderStart, Border{});
            QCOMPARE(look.shading.value_or(Shading{}).pattern, ShadingPattern::Clear);
            QVERIFY(!look.shading.value_or(Shading{}).fill.automatic);
        }
        const std::optional<Border> before = propsAt(window, 0).borderBottom;
        QVERIFY(inDialog<ParagraphDialog>(window, "paragraph", [&](ParagraphDialog& dialog) {
            QCOMPARE(field<QComboBox>(dialog, "Border style").currentText(), QString("Double"));
            click(dialog, "Above");
            choose(dialog, "Shading", "None");
            accept(dialog);
        }));
        QCOMPARE(propsAt(window, 0).borderTop, Border{});
        QCOMPARE(propsAt(window, 0).borderBottom, before);
        QCOMPARE(propsAt(window, 0).shading, Shading{});
    }

    // Each paragraph and side keeps what was not touched.
    void aPartOfMixedBordersIsChanged() {
        const Border thin{BorderStyle::Single, 4, fromPoints(1), {}},
            thick{BorderStyle::Dotted, 8, fromPoints(3), {false, 0x00FF00}};
        const auto framed = [](std::uint64_t id, const std::optional<Border>& top,
                               const std::optional<Border>& bottom) {
            Paragraph made = p(u"text");
            made.id = {id};
            ParagraphProps props;
            props.borderTop = top;
            props.borderBottom = bottom;
            made.props = ref(props);
            return block(std::move(made));
        };
        const Document document =
            withBody(mixed(), BlockList(std::vector<Block>{framed(1, thin, thin), framed(2, thick, {}),
                                                           framed(3, {}, thick), framed(4, thick, thick)}));
        MainWindow window(document);
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(3, 4));
        const auto withWidth = [](Border border, std::uint32_t width) {
            border.eighthPoints = width;
            return border;
        };
        const auto change = [&window](const char* name, const QString& choice) {
            return inDialog<ParagraphDialog>(window, "paragraph", [&](ParagraphDialog& dialog) {
                field<QTabWidget>(dialog, "Parts").setCurrentIndex(2);
                QCOMPARE(field<QCheckBox>(dialog, "Above").checkState(), Qt::PartiallyChecked);
                auto& box = field<QComboBox>(dialog, name);
                QVERIFY(box.isEnabled());
                QCOMPARE(box.currentIndex(), -1); // it is mixed
                choose(dialog, name, choice);
                accept(dialog);
            });
        };
        QVERIFY(change("Border width", "6 pt"));
        QCOMPARE(propsAt(window, 0).borderTop, withWidth(thin, 48));
        QCOMPARE(propsAt(window, 0).borderBottom, withWidth(thin, 48));
        QCOMPARE(propsAt(window, 1).borderTop, withWidth(thick, 48));
        QCOMPARE(propsAt(window, 1).borderBottom, Border{}); // there is still none
        QCOMPARE(propsAt(window, 2).borderTop, Border{});
        QCOMPARE(propsAt(window, 2).borderBottom, withWidth(thick, 48));
        QCOMPARE(propsAt(window, 3).borderTop, thick); // not selected
        press(window, "undo");                         // one step
        QVERIFY(window.session().editor().document() == document);
        QVERIFY(change("Border width", numberText(0.5) + " pt")); // that of one of them
        QCOMPARE(propsAt(window, 1).borderTop, withWidth(thick, 4));
        press(window, "undo");
        QVERIFY(change("Border style", "Double"));
        QCOMPARE(propsAt(window, 0).borderTop.value_or(Border()).style, BorderStyle::Double);
        QCOMPARE(propsAt(window, 0).borderTop.value_or(Border()).eighthPoints, 4U);
        QCOMPARE(propsAt(window, 1).borderTop.value_or(Border()).style, BorderStyle::Double);
        QCOMPARE(propsAt(window, 1).borderTop.value_or(Border()).color, thick.color);
        press(window, "undo");
        QVERIFY(change("Border color", "Blue"));
        QCOMPARE(propsAt(window, 0).borderTop.value_or(Border()).color,
                 propsAt(window, 1).borderTop.value_or(Border()).color);
        QVERIFY(propsAt(window, 0).borderTop != thin && propsAt(window, 1).borderTop != thick);
        QCOMPARE(propsAt(window, 1).borderTop.value_or(Border()).style, BorderStyle::Dotted);
    }

    void aMixedBorderIsTakenAwayOrDrawnEverywhere() {
        Document document = mixed();
        MainWindow window(document);
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 1));
        window.canvas().run([](const EditContext& context) {
            return applyParagraphProps(
                context, ParagraphPropsPatch().set(&ParagraphProps::borderTop,
                                                   Border{BorderStyle::Double, 12, 0, {false, 0xFF0000}}));
        });
        press(window, "selectAll");
        for (const bool isThere : {true, false}) {
            QVERIFY(inDialog<ParagraphDialog>(window, "paragraph", [&](ParagraphDialog& dialog) {
                field<QTabWidget>(dialog, "Parts").setCurrentIndex(2);
                click(dialog, "Above"); // the first time from mixed to there
                QCOMPARE(field<QCheckBox>(dialog, "Above").isChecked(), isThere);
                accept(dialog);
            }));
            for (const std::size_t index : {0U, 1U}) {
                const Border shown = propsAt(window, index).borderTop.value_or(Border());
                QCOMPARE(shown.style, isThere ? BorderStyle::Single : BorderStyle::None);
                QCOMPARE(shown.eighthPoints, isThere ? 4U : 0U);
            }
        }
    }

    // ---- Styles ----

    void aStyleIsMadeChangedAndUsed() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        click(window, at(2, 1));
        QVERIFY(inDialog<StylesDialog>(window, "styles", [&](StylesDialog& dialog) {
            auto& list = field<QListWidget>(dialog, "Styles");
            QCOMPARE(list.currentItem()->text(), QString("Normal")); // that of the text
            QVERIFY(!field<QLineEdit>(dialog, "Name").isEnabled());
            click(dialog, "New Paragraph Style");
            QVERIFY(field<QLineEdit>(dialog, "Name").hasFocus());
            fill(dialog, "Name", "Quote");
            choose(dialog, "Next paragraph", "Normal");
            QCOMPARE(list.currentItem()->text(), QString("Quote"));
            QTimer::singleShot(0, &dialog, [] {
                auto* font = qobject_cast<FontDialog*>(QApplication::activeModalWidget());
                QVERIFY(font);
                click(*font, "Italic");
                font->accept();
            });
            click(dialog, "Font…");
            QTimer::singleShot(0, &dialog, [] {
                auto* open = qobject_cast<ParagraphDialog*>(QApplication::activeModalWidget());
                QVERIFY(open);
                fill(*open, "Space before", "24");
                choose(*open, "Alignment", "Right");
                fill(*open, "Position", inUnits(72));
                open->accept();
            });
            click(dialog, "Paragraph…");
            dialog.accept();
        }));
        const Ref<StyleSheet> sheet = window.session().editor().document().styles;
        const Style made = *sheet->styles.back();
        QCOMPARE(made.name, std::u16string(u"Quote"));
        QVERIFY(made.custom);
        QCOMPARE(made.basedOn, StyleId("Normal"));
        QCOMPARE(made.next, StyleId("Normal"));
        QCOMPARE(made.run->italic, true);
        QVERIFY(!made.run->bold && !made.run->size);
        QCOMPARE(made.paragraph->spaceBefore, fromPoints(24));
        QCOMPARE(made.paragraph->alignment, Alignment::End);
        QCOMPARE(made.paragraph->tabs.value_or(std::vector<TabStop>{}).size(), std::size_t{1});
        QComboBox& box = boxOf(window, "style");
        QVERIFY(box.findText("Quote") >= 0); // at once in the toolbar
        box.setCurrentIndex(box.findText("Quote"));
        Q_EMIT box.activated(box.currentIndex());
        QCOMPARE(lookAt(window, 1, 0).italic, true);
        press(window, "undo");
        press(window, "undo"); // all of the dialog
        QVERIFY(*window.session().editor().document().styles == *mixed().styles);
        QVERIFY(!window.session().editor().undoLabel());
    }

    void aStyleIsDeleted() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        click(window, at(2, 1));
        QVERIFY(inDialog<StylesDialog>(window, "styles", [&](StylesDialog& dialog) {
            QVERIFY(!field<QPushButton>(dialog, "Delete").isEnabled()); // it is built in
            click(dialog, "New Paragraph Style");
            click(dialog, "New Paragraph Style"); // with another name, based on the first
            QVERIFY(field<QPushButton>(dialog, "Delete").isEnabled());
            dialog.accept();
        }));
        const auto& made = window.session().editor().document().styles->styles;
        const StyleId first = (*(made.end() - 2))->id, second = made.back()->id;
        QCOMPARE(made.back()->basedOn, first);
        window.canvas().run([&](const EditContext& context) { return applyStyle(context, first); });
        QVERIFY(inDialog<StylesDialog>(window, "styles", [&](StylesDialog& dialog) {
            click(dialog, "Delete");
            dialog.accept();
        }));
        QCOMPARE(paragraph(window, 1)->props->style, StyleId("Normal")); // what it was based on
        QCOMPARE(window.session().editor().document().styles->find(second)->basedOn, StyleId("Normal"));
        press(window, "undo");
        QCOMPARE(paragraph(window, 1)->props->style, first);
    }

    void whatIsTypedNextDoesNotNameADeletedStyle() {
        MainWindow window(styledText({{"", u"one"}}));
        QVERIFY(isReady(window));
        Style mine;
        mine.kind = StyleKind::Character;
        mine.name = u"Mine";
        window.canvas().run([&](const EditContext& context) { return createStyle(context, mine); });
        const StyleId id = window.session().editor().document().styles->styles.back()->id;
        select(window, at(1, 1), at(1, 1));
        window.canvas().run([&](const EditContext& context) { return applyStyle(context, id); });
        QCOMPARE(window.session().editor().context().typingProps->style, id);
        QVERIFY(inDialog<StylesDialog>(window, "styles", [&](StylesDialog& dialog) {
            auto& list = *dialog.findChild<QListWidget*>();
            list.setCurrentItem(list.findItems("Mine", Qt::MatchExactly).front());
            click(dialog, "Delete");
            dialog.accept();
        }));
        type(window, "x");
        QCOMPARE(textOf(window), QString("oxne"));
        for (const Run& run : paragraph(window, 0)->runs)
            QVERIFY(!run.props->style);
    }

    void badNamesAreRefused() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        QVERIFY(inDialog<StylesDialog>(window, "styles", [&](StylesDialog& dialog) {
            click(dialog, "New Paragraph Style");
            for (const auto& [bad, problem] :
                 {std::pair("hEaDiNg 1", "There is another style with this name."),
                  std::pair("", "A style needs a name."), std::pair("   ", "A style needs a name.")}) {
                fill(dialog, "Name", bad);
                accept(dialog);
                QVERIFY2(dialog.isVisible(), bad);
                QCOMPARE(field<QLabel>(dialog, "Problem").text(), QString(problem));
                QVERIFY(field<QLineEdit>(dialog, "Name").hasFocus());
            }
            fill(dialog, "Name", "Fine");
            accept(dialog); // takes the name along
            QVERIFY(!dialog.isVisible());
        }));
        QCOMPARE(window.session().editor().document().styles->styles.back()->name, std::u16string(u"Fine"));
    }

    void noStyleCanBeBasedOnItself() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        QVERIFY(inDialog<StylesDialog>(window, "styles", [&](StylesDialog& dialog) {
            auto& base = field<QComboBox>(dialog, "Based on");
            click(dialog, "New Paragraph Style");
            fill(dialog, "Name", "One");
            click(dialog, "New Paragraph Style");
            fill(dialog, "Name", "Two"); // based on One
            QVERIFY(base.findText("One") >= 0);
            QCOMPARE(base.currentText(), QString("One"));
            QCOMPARE(base.findText("Two"), -1);
            auto& list = field<QListWidget>(dialog, "Styles");
            list.setCurrentItem(list.findItems("One", Qt::MatchExactly).front());
            QCOMPARE(base.findText("One"), -1);
            QCOMPARE(base.findText("Two"), -1); // would make a circle
            QVERIFY(base.findText("Heading 1") >= 0);
            QCOMPARE(base.findText("Hyperlink"), -1); // of another kind
            choose(dialog, "Based on", "Heading 1");
            click(dialog, "New Character Style");
            QCOMPARE(base.findText("Heading 1"), -1);
            QVERIFY(!field<QComboBox>(dialog, "Next paragraph").isEnabled());
            QVERIFY(!field<QPushButton>(dialog, "Paragraph…").isEnabled());
            dialog.accept();
        }));
        const Ref<StyleSheet> sheet = window.session().editor().document().styles;
        const auto one = std::ranges::find(sheet->styles, std::u16string(u"One"),
                                           [](const Ref<Style>& each) { return each->name; });
        QVERIFY(one != sheet->styles.end());
        QCOMPARE((*one)->basedOn, StyleId("Heading1"));
        QCOMPARE(sheet->styles.back()->kind, StyleKind::Character);
    }

    void stylesCanBeCancelled() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        for (const bool isChanged : {true, false})
            QVERIFY(inDialog<StylesDialog>(window, "styles", [&](StylesDialog& dialog) {
                if (isChanged) {
                    click(dialog, "New Paragraph Style");
                    cancel(dialog);
                } else {
                    accept(dialog);
                }
            }));
        QVERIFY(!window.session().editor().isModified());
        QVERIFY(!window.session().editor().undoLabel());
    }

    // ---- The preview ----

    void thePreviewFollows() {
        MainWindow window(mixed());
        QVERIFY(isReady(window));
        click(window, at(2, 1));
        const auto picture = [](QDialog& dialog) {
            return field<LookPreview>(dialog, "Preview").grab().toImage();
        };
        QVERIFY(inDialog<FontDialog>(window, "font", [&](FontDialog& dialog) {
            const QImage before = picture(dialog);
            click(dialog, "Bold");
            const QImage bold = picture(dialog);
            QVERIFY(bold != before);
            fill(dialog, "Size", "1638"); // is cut off, and does not take long
            QVERIFY(picture(dialog) != bold);
            fill(dialog, "Size", "");
            QCOMPARE(picture(dialog), bold);
            cancel(dialog);
        }));
        QVERIFY(inDialog<ParagraphDialog>(window, "paragraph", [&](ParagraphDialog& dialog) {
            const QImage before = picture(dialog);
            choose(dialog, "Alignment", "Center");
            const QImage centered = picture(dialog);
            QVERIFY(centered != before);
            fill(dialog, "Space before", "1584");
            fill(dialog, "Indent before the text", "-10");
            QVERIFY(picture(dialog) != centered);
            cancel(dialog);
        }));
    }

    void allFieldsHaveNamesAndAreReachedByTab_data() {
        QTest::addColumn<QString>("place");
        QTest::addColumn<QStringList>("fields"); // some of those that have to be reached
        QTest::addColumn<int>("least");          // of all that are, on all parts of the dialog
        QTest::newRow("font") << "words" << QStringList{"Size", "Bold"} << 10;
        QTest::newRow("paragraph") << "words" << QStringList{"Space before", "Position", "Above", "Shading"}
                                   << 25;
        QTest::newRow("styles") << "words" << QStringList{"Styles", "Based on"} << 9;
        QTest::newRow("tableProperties")
            << "cell" << QStringList{"Table width", "Row height", "Column width", "Above"} << 15;
        QTest::newRow("pageSetup") << "words"
                                   << QStringList{"Left margin", "Paper width", "Header from the edge"} << 12;
        QTest::newRow("insertTable") << "words" << QStringList{"Columns", "Rows"} << 4;
        QTest::newRow("image") << "picture" << QStringList{"Width", "Height", "Alternative text"} << 6;
    }
    void allFieldsHaveNamesAndAreReachedByTab() {
        QFETCH(const QString, place);
        QFETCH(const QStringList, fields);
        QFETCH(const int, least);
        MainWindow window(everything(), fakeTools());
        QVERIFY(isReady(window));
        goTo(window, place);
        QVERIFY(inDialog<QDialog>(window, QTest::currentDataTag(), [&](QDialog& dialog) {
            for (QWidget* each : dialog.findChildren<QWidget*>())
                if (each->focusPolicy() & Qt::TabFocus && !each->focusProxy() && each->window() == &dialog &&
                    !each->objectName().startsWith("qt_"))
                    QVERIFY2(!QAccessible::queryAccessibleInterface(each)->text(QAccessible::Name).isEmpty(),
                             each->metaObject()->className());
            QSet<const QWidget*> reached;
            auto* parts = dialog.findChild<QTabWidget*>();
            for (int part = 0; part < (parts ? parts->count() : 1); ++part) {
                if (parts) {
                    parts->setCurrentIndex(part);
                    parts->tabBar()->setFocus();
                }
                const QWidget* first = QApplication::focusWidget();
                QVERIFY(first);
                int count = 0;
                do {
                    reached += QApplication::focusWidget();
                    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
                    ++count;
                } while (QApplication::focusWidget() != first && count < 50);
                QVERIFY(count < 50);
                for (const QWidget* each : dialog.findChildren<QWidget*>()) {
                    const bool isField =
                        qobject_cast<const QLineEdit*>(each) || qobject_cast<const QComboBox*>(each) ||
                        qobject_cast<const QAbstractSpinBox*>(each) || qobject_cast<const QCheckBox*>(each) ||
                        qobject_cast<const QPushButton*>(each) || qobject_cast<const QListWidget*>(each) ||
                        qobject_cast<const QPlainTextEdit*>(each);
                    if (isField && each->isVisible() && each->isEnabled() && !each->focusProxy())
                        QVERIFY2(reached.contains(each), qPrintable(each->accessibleName()));
                }
            }
            QStringList names;
            for (const QWidget* each : std::as_const(reached))
                names += each->accessibleName();
            for (const QString& name : fields)
                QVERIFY2(names.contains(name), qPrintable(name + " is not in " + names.join(", ")));
            QVERIFY2(reached.size() >= least, qPrintable(QString::number(reached.size())));
            cancel(dialog);
        }));
    }
};

QTEST_MAIN(FormatDialogsTest)
#include "format_dialogs_test.moc"

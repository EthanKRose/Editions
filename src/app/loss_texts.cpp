#include "app/loss_texts.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <string_view>

namespace de {

namespace {

QString nameOf(LossCode code) {
    switch (code) {
    case LossCode::UnknownElement:
        return ListDialog::tr("Content that Editions does not know");
    case LossCode::DamagedPart:
        return ListDialog::tr("A damaged part of the file");
    case LossCode::UnreadablePicture:
        return ListDialog::tr("A picture that cannot be read");
    case LossCode::Footnote:
        return ListDialog::tr("The text of a note");
    case LossCode::OutOfRange:
        return ListDialog::tr("A number that is too small or too large");
    case LossCode::UnsupportedValue:
        return ListDialog::tr("A setting that Editions does not have");
    case LossCode::Repeated:
        return ListDialog::tr("Something that is there twice");
    case LossCode::Repaired:
        return ListDialog::tr("A mistake in the file");
    case LossCode::MissingTarget:
        return ListDialog::tr("Something that the file refers to and does not have");
    case LossCode::LinkedPicture:
        return ListDialog::tr("A picture that is not in the file");
    case LossCode::NotShown:
        return ListDialog::tr("Formatting that is not shown yet");
    case LossCode::NotInFormat:
        return ListDialog::tr("Not possible in this kind of file");
    case LossCode::Encoding:
        return ListDialog::tr("Characters of the file");
    case LossCode::MarkupAsText:
        return ListDialog::tr("Markup that is not read as such");
    case LossCode::More:
        return ListDialog::tr("More of this kind");
    default: // a code that is newer than this list
        return ListDialog::tr("Something else");
    }
}

QString nameOf(LossSeverity severity) {
    switch (severity) {
    case LossSeverity::Preserved:
        return ListDialog::tr("Kept");
    case LossSeverity::Approximated:
        return ListDialog::tr("Changed");
    case LossSeverity::Lost:
        break;
    }
    return ListDialog::tr("Missing");
}

// What a user calls the content with this name in a .docx file. Empty: there are no other words for it.
QString plainNameOf(const LossItem& item) {
    struct Name {
        std::u16string_view detail;
        const char* words;
    };
    static constexpr std::array names{
        Name{u"w:trackRevisions", QT_TRANSLATE_NOOP("de::ListDialog", "The setting to track changes")},
        Name{u"w:documentProtection", QT_TRANSLATE_NOOP("de::ListDialog", "The protection of the file")},
        Name{u"w:lock", QT_TRANSLATE_NOOP("de::ListDialog", "The lock of a form field")},
        Name{u"w:comment", QT_TRANSLATE_NOOP("de::ListDialog", "A comment, which is not shown yet")},
        Name{u"w:rPrChange",
             QT_TRANSLATE_NOOP("de::ListDialog",
                               "A tracked change of formatting, of a table or of the end of a paragraph, "
                               "which is not marked yet")},
        Name{u"w:footnote",
             QT_TRANSLATE_NOOP("de::ListDialog", "A footnote, of which only the number is shown yet")},
        Name{u"w:cols",
             QT_TRANSLATE_NOOP("de::ListDialog", "A section with several columns, shown in one column")},
        Name{u"w:type",
             QT_TRANSLATE_NOOP("de::ListDialog",
                               "A section that does not start on the next page, shown as if it did")},
        Name{u"wp:anchor", QT_TRANSLATE_NOOP("de::ListDialog",
                                             "A picture beside or behind the text, shown in a line of it")},
        Name{u"a:xfrm",
             QT_TRANSLATE_NOOP("de::ListDialog", "A turned or mirrored picture, shown as it was before")},
        Name{u"w:tblpPr",
             QT_TRANSLATE_NOOP("de::ListDialog", "A table with text around it, shown as an ordinary one")},
        Name{u"w:framePr",
             QT_TRANSLATE_NOOP("de::ListDialog",
                               "A text frame or a drop capital, shown as an ordinary paragraph")},
        Name{u"w:pgBorders",
             QT_TRANSLATE_NOOP("de::ListDialog", "Borders around pages, which are not shown yet")},
        Name{u"w:lnNumType", QT_TRANSLATE_NOOP("de::ListDialog", "Line numbers, which are not shown yet")},
        Name{u"w:mirrorMargins",
             QT_TRANSLATE_NOOP("de::ListDialog", "Mirrored margins, which are not shown yet")},
        Name{u"w:drawing", QT_TRANSLATE_NOOP("de::ListDialog", "A drawing, shape or text box")},
        Name{u"w:pict", QT_TRANSLATE_NOOP("de::ListDialog", "A drawing, shape or text box")},
        Name{u"mc:AlternateContent", QT_TRANSLATE_NOOP("de::ListDialog", "A drawing, shape or text box")},
        Name{u"w:object", QT_TRANSLATE_NOOP("de::ListDialog", "An embedded object")},
        Name{u"m:oMath", QT_TRANSLATE_NOOP("de::ListDialog", "An equation")},
        Name{u"m:oMathPara", QT_TRANSLATE_NOOP("de::ListDialog", "An equation")},
        Name{u"w:endnoteReference", QT_TRANSLATE_NOOP("de::ListDialog", "An endnote")},
        Name{u"w:fldChar", QT_TRANSLATE_NOOP("de::ListDialog", "A field that Editions does not update")},
        Name{u"w:ptab", QT_TRANSLATE_NOOP("de::ListDialog", "A tab that is aligned to the margin")}};
    // Another severity says that something else happened to it.
    if (item.severity == LossSeverity::Preserved &&
        (item.code == LossCode::NotShown || item.code == LossCode::UnknownElement))
        if (const auto* found = std::ranges::find(names, item.detail, &Name::detail); found != names.end())
            return ListDialog::tr(found->words);
    return {};
}

// Where the user has to know more than that something is there: it is about what he does next.
bool isAboutEditing(const LossItem& item) {
    return item.code == LossCode::NotShown &&
           (item.detail == u"w:trackRevisions" || item.detail == u"w:documentProtection" ||
            item.detail == u"w:lock");
}

} // namespace

std::vector<LossItem> itemsOf(const LossReport& report, LossSeverity severity) {
    std::vector<LossItem> result;
    for (const LossItem& item : report.items)
        if (item.severity == severity)
            result.push_back(item);
    return result;
}

QString thingsIn(const std::vector<LossItem>& items) {
    qint64 count = 0;
    for (const LossItem& item : items)
        count += item.count;
    return count == 1 ? ListDialog::tr("1 thing") : ListDialog::tr("%1 things").arg(count);
}

QStringList linesOf(const std::vector<LossItem>& items) {
    QStringList result;
    std::vector<qint64> counts;
    for (const LossItem& item : items) {
        const QString words = plainNameOf(item);
        QString line =
            nameOf(item.severity) + QStringLiteral(": ") + (words.isEmpty() ? nameOf(item.code) : words);
        if (words.isEmpty() && !item.detail.empty())
            line += QStringLiteral(" (") + QString::fromStdU16String(item.detail).simplified() + QChar(')');
        const qsizetype known = result.indexOf(line); // two names can have the same words
        if (known < 0) {
            result += line;
            counts.push_back(item.count);
        } else {
            counts[static_cast<std::size_t>(known)] += item.count;
        }
    }
    for (std::size_t i = 0; i < counts.size(); ++i)
        if (counts[i] > 1)
            result[static_cast<qsizetype>(i)] += ListDialog::tr(", %1 times").arg(counts[i]);
    return result;
}

QString openingNotice(const ImportResult& opened) {
    QStringList parts;
    if (opened.isTemplate)
        parts +=
            ListDialog::tr("This is a new document from a template. The template itself stays as it is.");
    if (opened.isPartial)
        parts +=
            ListDialog::tr("A part of the file is damaged, so something is missing here. The file itself "
                           "is as it was.");
    auto kept = itemsOf(opened.report, LossSeverity::Preserved);
    if (std::ranges::find(kept, u"w:trackRevisions", &LossItem::detail) != kept.end())
        parts += ListDialog::tr(
            "Track Changes is on in this file, but Editions does not mark what you change yet.");
    if (std::ranges::any_of(kept, [](const LossItem& item) {
            return isAboutEditing(item) && item.detail != u"w:trackRevisions";
        }))
        parts += ListDialog::tr("This file or a part of it is protected, but Editions lets you change it.");
    std::erase_if(kept, isAboutEditing);
    if (!kept.empty())
        parts +=
            ListDialog::tr("This document contains %1 that can be kept but not edited.").arg(thingsIn(kept));
    if (const auto changed = itemsOf(opened.report, LossSeverity::Approximated); !changed.empty())
        parts += ListDialog::tr("Changed while opening: %1.").arg(thingsIn(changed));
    if (const auto lost = itemsOf(opened.report, LossSeverity::Lost); !lost.empty())
        parts += ListDialog::tr("Missing here: %1.").arg(thingsIn(lost));
    return parts.join(QChar(' '));
}

ListDialog::ListDialog(const QString& title, const QString& text, const QStringList& lines, QWidget* parent)
    : QDialog(parent), buttons_(new QDialogButtonBox) {
    setWindowTitle(title);
    auto* column = new QVBoxLayout(this);
    auto* label = new QLabel(text);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    column->addWidget(label);
    auto* list = new QListWidget;
    list->addItems(lines);
    list->setAccessibleName(title);
    list->setCurrentRow(0);
    list->setWordWrap(true);
    column->addWidget(list, 1);
    column->addWidget(buttons_);
    connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
    resize(480, 320);
}

} // namespace de

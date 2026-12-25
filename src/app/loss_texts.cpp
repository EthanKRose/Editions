#include "app/loss_texts.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>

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
    for (const LossItem& item : items) {
        QString line = nameOf(item.severity) + QStringLiteral(": ") + nameOf(item.code);
        if (!item.detail.empty())
            line += QStringLiteral(" (") + QString::fromStdU16String(item.detail).simplified() + QChar(')');
        if (item.count > 1)
            line += ListDialog::tr(", %1 times").arg(item.count);
        result += line;
    }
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
    if (const auto kept = itemsOf(opened.report, LossSeverity::Preserved); !kept.empty())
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

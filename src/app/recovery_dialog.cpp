#include "app/recovery_dialog.h"

#include "app/recovery_entry.h"

#include <QAccessible>
#include <QAccessibleAnnouncementEvent>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace de {

namespace {

QString lineOf(const RecoveryEntry& entry) {
    const QString& path = entry.file().path;
    const QString time = QLocale::system().toString(entry.time(), QLocale::ShortFormat);
    if (path.isEmpty())
        return RecoveryDialog::tr("Untitled, %1").arg(time);
    return RecoveryDialog::tr("%1, %2, in %3")
        .arg(shownName(path), time, QDir::toNativeSeparators(QFileInfo(path).absolutePath()));
}

} // namespace

RecoveryDialog::RecoveryDialog(std::vector<std::shared_ptr<RecoveryEntry>> entries, const FileTools& tools,
                               QWidget* parent)
    : QDialog(parent), entries_(std::move(entries)), list_(new QListWidget), status_(new QLabel),
      open_(new QPushButton(tr("&Open"))), discard_(new QPushButton(tr("&Discard"))), opener_(tools) {
    setWindowTitle(tr("Recover Documents"));
    auto* column = new QVBoxLayout(this);
    auto* label =
        new QLabel(tr("Editions ended unexpectedly. These documents had changes that were not saved. "
                      "Opening one changes no file until you save it. Discarding one deletes the "
                      "changes for good."));
    label->setWordWrap(true);
    column->addWidget(label);
    for (const auto& each : entries_)
        list_->addItem(lineOf(*each));
    list_->setAccessibleName(tr("Documents that were not saved"));
    list_->setWordWrap(true);
    list_->setCurrentRow(0);
    column->addWidget(list_, 1);
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    column->addWidget(status_);
    auto* buttons = new QDialogButtonBox;
    buttons->addButton(open_, QDialogButtonBox::ActionRole);
    buttons->addButton(discard_, QDialogButtonBox::ActionRole);
    QPushButton* later = buttons->addButton(tr("Decide &Later"), QDialogButtonBox::RejectRole);
    discard_->setAutoDefault(false); // so that Enter never deletes
    later->setAutoDefault(false);
    open_->setDefault(true);
    column->addWidget(buttons);
    connect(open_, &QPushButton::clicked, this, &RecoveryDialog::openCurrent);
    connect(list_, &QListWidget::itemDoubleClicked, this, &RecoveryDialog::openCurrent);
    connect(discard_, &QPushButton::clicked, this, &RecoveryDialog::discardCurrent);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(&opener_, &FileOpener::opened, this, [this](const std::shared_ptr<const OpenedFile>& file) {
        const std::shared_ptr<RecoveryEntry> entry = entries_[rowOf(file->path)];
        Q_EMIT opened(entry, *file);
        activateWindow(); // the new one has come before it
        removeRow(rowOf(file->path));
    });
    connect(&opener_, &FileOpener::failed, this, [this](const QString& path, const QString& why) {
        const std::size_t row = rowOf(path);
        const QString text = tr("%1: cannot be opened, %2. It stays here until you discard it.")
                                 .arg(lineOf(*entries_[row]), why);
        list_->item(static_cast<int>(row))->setText(text);
        say(text);
    });
    list_->setFocus();
    resize(520, 320);
}

std::size_t RecoveryDialog::rowOf(const QString& path) const {
    const auto found = std::ranges::find_if(
        entries_, [&](const auto& each) { return isSameFile(each->documentPath(), path); });
    return static_cast<std::size_t>(found - entries_.begin());
}

void RecoveryDialog::openCurrent() {
    if (list_->currentRow() < 0 || !opener_.current().isEmpty())
        return;
    say(tr("Opening…"));
    opener_.open(entries_[static_cast<std::size_t>(list_->currentRow())]->documentPath(), true);
}

void RecoveryDialog::discardCurrent() {
    if (list_->currentRow() < 0)
        return;
    const auto row = static_cast<std::size_t>(list_->currentRow());
    if (isSameFile(entries_[row]->documentPath(), opener_.current()))
        return; // it is there as a window in a moment
    if (entries_[row]->remove())
        removeRow(row);
    else
        say(tr("It cannot be deleted now. Another program may be using it."));
}

void RecoveryDialog::removeRow(std::size_t row) {
    say({});
    entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(row));
    delete list_->takeItem(static_cast<int>(row));
    list_->setFocus(); // no longer on Discard
    if (entries_.empty())
        accept();
}

void RecoveryDialog::say(const QString& text) {
    status_->setText(text);
    if (text.isEmpty())
        return;
    QAccessibleAnnouncementEvent announcement(this, text);
    QAccessible::updateAccessibility(&announcement);
}

} // namespace de

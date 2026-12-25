#pragma once

#include "app/file_opener.h"

#include <QDialog>

#include <cstddef>
#include <memory>
#include <vector>

class QLabel;
class QListWidget;
class QPushButton;

namespace de {

class RecoveryEntry;

// Offers what was kept of documents when Editions ended unexpectedly. Each can be opened or discarded; what
// is left when it closes is offered again at the next start. It closes by itself when nothing is left.
class RecoveryDialog : public QDialog {
    Q_OBJECT

public:
    RecoveryDialog(std::vector<std::shared_ptr<RecoveryEntry>> entries, const FileTools& tools,
                   QWidget* parent);

Q_SIGNALS:
    void opened(const std::shared_ptr<de::RecoveryEntry>& entry, const de::OpenedFile& file);

private:
    void openCurrent();
    void discardCurrent();
    std::size_t rowOf(const QString& path) const; // of the document that is kept there
    void removeRow(std::size_t row);
    void say(const QString& text);

    std::vector<std::shared_ptr<RecoveryEntry>> entries_; // as in the list
    QListWidget* list_;
    QLabel* status_;
    QPushButton *open_, *discard_;
    FileOpener opener_; // the last member, so that it ends first
};

} // namespace de

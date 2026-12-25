#pragma once

#include "io/base/importer.h"
#include "io/base/loss_report.h"

#include <QDialog>
#include <QString>
#include <QStringList>

#include <vector>

class QDialogButtonBox;

namespace de {

// What reports of reading and writing say to the user.

// What the bar says after a file was opened (docs/SPEC.md 8.4). Empty: there is nothing to say.
QString openingNotice(const ImportResult& opened);
// One line for each item.
QStringList linesOf(const std::vector<LossItem>& items);
// "1 thing", "3 things"; how many the items count together.
QString thingsIn(const std::vector<LossItem>& items);
std::vector<LossItem> itemsOf(const LossReport& report, LossSeverity severity);

// A text with a list below it, and buttons that the caller adds.
class ListDialog : public QDialog {
    Q_OBJECT

public:
    ListDialog(const QString& title, const QString& text, const QStringList& lines, QWidget* parent);
    QDialogButtonBox& buttons() { return *buttons_; }

private:
    QDialogButtonBox* buttons_;
};

} // namespace de

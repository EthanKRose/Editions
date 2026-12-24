#pragma once

#include "core/commands/find.h"
#include "core/edit/editor.h"
#include "platform/background_job.h"

#include <QString>
#include <QTimer>
#include <QWidget>

#include <cstdint>
#include <memory>
#include <optional>
#include <stop_token>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace de {

class DocumentSession;
class PageCanvas;
struct FoundText;

// The bar for find and replace (docs/SPEC.md 10), hidden until it is opened. It searches on a thread of its
// own while the user types, and again after each change of the document, so the count and the marks in the
// canvas follow. What is asked for before the result is there happens when it comes.
class FindBar : public QWidget {
    Q_OBJECT

public:
    // Both must outlive the bar.
    FindBar(DocumentSession& session, PageCanvas& canvas, QWidget* parent = nullptr);
    ~FindBar() override;
    FindBar(const FindBar&) = delete;
    FindBar(FindBar&&) = delete;
    FindBar& operator=(const FindBar&) = delete;
    FindBar& operator=(FindBar&&) = delete;

    void open(bool withReplace);      // with the text that is selected, if it is a short one
    void dismiss();                   // the focus is in the text then
    void go(FindDirection direction); // selects the next match and shows it; opens the bar if need be

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    TextQuery query() const;
    void search(); // the result so far is out of date
    void startSearch();
    void takeResult(std::shared_ptr<const FoundText> found);
    std::optional<std::size_t> currentMatch() const; // an index in `found_`
    void replaceOne();
    void replaceAllMatches();
    void showState();

    DocumentSession& session_;
    PageCanvas& canvas_;
    QLineEdit* find_;
    QLineEdit* with_;
    QWidget* replacingLabel_ = nullptr;
    QWidget* replacing_; // the buttons for it
    QCheckBox* matchCase_;
    QCheckBox* wholeWords_;
    QPushButton* previous_;
    QPushButton* next_;
    QPushButton* replace_;
    QPushButton* replaceAll_;
    QLabel* status_;
    QLabel* note_;

    std::shared_ptr<const FoundText> found_; // null: nothing to find, or not known yet
    bool isCurrent_ = false;                 // it is of this query and this version of the document
    std::uint64_t searches_ = 0;             // that were asked for
    std::stop_source wanted_;                // ends the one that runs when another is asked for
    std::optional<FindDirection> pending_;   // to go when the result is there
    // The match that go() came to but that no page shows, and what is selected instead.
    struct Unseen {
        std::size_t index = 0;
        Selection selection;
    };
    std::optional<Unseen> unseen_;
    QString report_;  // of the last replacement
    QTimer patience_; // before the bar says that it is still searching
    Subscription changes_;
    BackgroundJob job_; // the last member, so that it ends first
};

} // namespace de

#pragma once

#include "app/layout_controller.h"
#include "core/edit/editor.h"
#include "core/model/document.h"
#include "io/base/file_format.h"
#include "io/base/loss_report.h"
#include "io/base/text_form.h"
#include "platform/file_service.h"

#include <QString>

#include <optional>
#include <vector>

namespace de {

// A new, empty document on the paper that is usual where the user lives.
Document newDocument();

// What is known of the file of a document. A plain value.
struct FileState {
    QString path;                   // absolute; empty: it has no file yet
    std::optional<FileStamp> stamp; // of the file when it was read or written last
    // A damaged part of the file is missing here, and the user has not agreed yet to save over the file.
    bool isPartial = false;
    std::vector<LossItem> acceptedLosses; // about which the user does not want to be asked again
    // What the file has and the document does not, because the copy for recovery could not hold it. No writer
    // knows of it, so it is told with what the writer reports.
    std::vector<LossItem> missing;
    std::optional<FileFormat> format = {}; // empty: by the ending of the name
    TextForm form = {};                    // of a text file, which saving keeps
};

// One open document: owns its editor and its pages, which follow every change, and knows its file. For the
// thread of the user interface.
class DocumentSession {
public:
    explicit DocumentSession(Document document, LayoutTools tools = {});

    Editor& editor() { return editor_; }
    LayoutController& layout() { return layout_; }
    FileState& file() { return file_; }

private:
    FileState file_;
    Editor editor_;
    LayoutController layout_;
    Subscription changes_; // the last member, because it refers to the others
};

} // namespace de

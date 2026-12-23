#pragma once

#include "app/layout_controller.h"
#include "core/edit/editor.h"
#include "core/model/document.h"

namespace de {

// A new, empty document on the paper that is usual where the user lives.
Document newDocument();

// One open document: owns its editor and its pages, which follow every change. For the thread of the user
// interface.
class DocumentSession {
public:
    explicit DocumentSession(Document document, LayoutTools tools = {});

    Editor& editor() { return editor_; }
    LayoutController& layout() { return layout_; }

private:
    Editor editor_;
    LayoutController layout_;
    Subscription changes_; // the last member, because it refers to the others
};

} // namespace de

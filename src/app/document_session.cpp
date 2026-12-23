#include "app/document_session.h"

#include "core/style/default_document.h"

#include <QLocale>

#include <utility>

namespace de {

Document newDocument() {
    // Not QLocale(), which useSameShapingEverywhere() sets.
    const bool isUs = QLocale::system().measurementSystem() == QLocale::ImperialUSSystem;
    return defaultDocument(isUs ? PageSize::Letter : PageSize::A4);
}

DocumentSession::DocumentSession(Document document, LayoutTools tools)
    : editor_(std::move(document)), layout_(nullptr, std::move(tools)),
      changes_(editor_.onChange([this](const Change& change) { layout_.documentChanged(change); })) {
    layout_.setDocument(editor_.document());
}

} // namespace de

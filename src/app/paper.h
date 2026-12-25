#pragma once

#include "app/file_tools.h"
#include "layout/layout_state.h"

#include <QString>

#include <cstdint>
#include <functional>

class QPrinter;
class QWidget;

namespace de {

class DocumentSession;

// Waits until the pages of the newest version are ready for paper, with a dialog in front of the window if
// that takes long. False if they cannot be made, which it says, or if the user does not want to wait.
bool waitForPages(DocumentSession& session, QWidget* window);

enum class Printing : std::uint8_t { Done, Stopped, Failed, NoPages }; // of the chosen ones

// Draws the pages that the printer is set to, each on paper of its own size, or if another paper is set than
// that of the first page, on that one, made smaller if need be. `goOn` hears before each page how many are
// done and how many there are, and stops it by false.
Printing printPages(QPrinter& printer, const LayoutState& layout,
                    const std::function<bool(int done, int all)>& goOn);
// The paper of the first page, all pages, nothing chosen yet.
void prepare(QPrinter& printer, const LayoutState& layout, const QString& title);

// Asks for a printer and prints, with a dialog that shows how far it is.
void printDocument(DocumentSession& session, const FileTools& tools, const QString& title, QWidget* window);

} // namespace de

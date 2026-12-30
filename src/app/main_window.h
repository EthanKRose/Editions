#pragma once

#include "app/document_session.h"
#include "app/file_tools.h"

#include <QMainWindow>
#include <QTimer>

#include <cstdint>
#include <memory>

class QLabel;

namespace de {

class ActionRegistry;
class Autosave;
class FindBar;
class FileOpener;
class FileSaver;
class HeaderBar;
class FormatToolbar;
class MessageBar;
class PageCanvas;
class RecoveryEntry;
enum class FileAction : std::uint8_t;
struct OpenedFile;

// The window of one document, which it owns. Its widgets and actions belong to it through Qt's parent-child
// system.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    // Tests bring their own document and tools. Windows that this one opens get the same tools, and delete
    // themselves when they are closed.
    explicit MainWindow(Document document = newDocument(), LayoutTools tools = {}, FileTools files = {});
    ~MainWindow() override;
    MainWindow(const MainWindow&) = delete;
    MainWindow(MainWindow&&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;
    MainWindow& operator=(MainWindow&&) = delete;

    DocumentSession& session() { return session_; }
    PageCanvas& canvas() { return *canvas_; }
    FormatToolbar& toolbar() { return *toolbar_; }
    HeaderBar& headerBar() { return *headerBar_; }
    FindBar& findBar() { return *findBar_; }
    ActionRegistry& registry() { return *actions_; }
    const ActionRegistry& registry() const { return *actions_; }

    // Opens it in a window of its own, or shows the window that has it. This one closes then if it is new and
    // nothing was done in it. `isChosen`: see FileOpener::open().
    void open(const QString& path, bool isChosen);
    // The window that has this file, or is about to write it. Null: there is none.
    static MainWindow* showing(const QString& path);
    static QList<MainWindow*> all();
    // At the start of the app: asks about the documents that were not saved when it ended unexpectedly.
    void offerRecovery();
    // Whether the app can end now. If not, the windows ask one after the other, and Quit comes again when all
    // have agreed.
    static bool canQuit();

protected:
    bool event(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override; // beside the pages
    void dropEvent(QDropEvent* event) override;

private:
    void showView(); // in the status bar, and what can be done now
    void connectFiles();
    void showTitle();
    void showWork(); // that a file is read or written, if it takes long
    void act(FileAction what);
    MainWindow& openWindow(Document document, FileState file = {});
    bool isBlank();        // a new document without a change
    void finishAndClose(); // stays if the user wants that
    void openMany(const QStringList& files);
    void askForFiles();
    void present(const OpenedFile& file);
    void presentRecovered(const std::shared_ptr<RecoveryEntry>& entry, const OpenedFile& file);
    void sayAtOpening(const QString& text, const LossReport& report); // nothing if the text is empty
    void tell(const QString& path, const QString& why);
    void tellWritten(const QString& text, const LossReport& missing);
    void showItems(const QString& title, const QString& text, const LossReport& report);

    LayoutTools layoutTools_; // for more windows
    FileTools fileTools_;
    DocumentSession session_;
    PageCanvas* canvas_ = nullptr;
    ActionRegistry* actions_ = nullptr;
    FormatToolbar* toolbar_ = nullptr;
    HeaderBar* headerBar_ = nullptr;
    FindBar* findBar_ = nullptr;
    FileOpener* opener_ = nullptr;
    FileSaver* saver_ = nullptr;
    Autosave* autosave_ = nullptr; // ends itself, see retire()
    MessageBar *work_ = nullptr, *notice_ = nullptr, *warning_ = nullptr;
    QTimer patience_;              // until work_ shows
    bool hasOpenedOthers_ = false; // files, in other windows
    bool isClosing_ = false;       // it asks or waits before that
    bool hasAgreedToClose_ = false;
    QLabel* page_ = nullptr;
    QLabel* zoom_ = nullptr;
};

} // namespace de

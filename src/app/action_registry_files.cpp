// The entries of the ActionRegistry for files and windows.
#include "app/action_registry.h"
#include "app/file_tools.h"
#include "app/page_canvas.h"

#include <QAction>
#include <QDir>
#include <QFileInfo>
#include <QKeySequence>
#include <QMenu>

namespace de {

void ActionRegistry::addFiles(bool canSave) {
    const QString file = tr("&File");
    const auto keysFor = [](QKeySequence::StandardKey standard, const QKeySequence& other) {
        const QList<QKeySequence> keys = QKeySequence::keyBindings(standard);
        return keys.isEmpty() ? QList<QKeySequence>{other} : keys;
    };
    const auto addFile = [&](const char* id, const QString& text, const QList<QKeySequence>& keys,
                             FileAction what, std::function<bool()> isEnabled = {}) -> Entry& {
        return add(id, file, text, keys, [this, what] { Q_EMIT fileWanted(what); }, std::move(isEnabled));
    };
    const auto isIdle = [this] { return !isWriting_; };

    addFile("new", tr("&New"), keysFor(QKeySequence::New, {Qt::CTRL | Qt::Key_N}), FileAction::New);
    addFile("open", tr("&Open…"), keysFor(QKeySequence::Open, {Qt::CTRL | Qt::Key_O}), FileAction::Open);
    recent_ = addMenu("openRecent", file, tr("Open &Recent"), {Qt::CTRL | Qt::Key_F12});
    recentShown_ = {QString()}; // none that there can be
    readRecent();

    addFile("close", tr("&Close"), keysFor(QKeySequence::Close, {Qt::CTRL | Qt::Key_W}), FileAction::Close)
        .startsGroup = true;
    if (canSave) { // a feature that is not there does not show
        addFile("save", tr("&Save"), keysFor(QKeySequence::Save, {Qt::CTRL | Qt::Key_S}), FileAction::Save,
                isIdle);
        addFile("saveAs", tr("Save &As…"), keysFor(QKeySequence::SaveAs, {Qt::CTRL | Qt::SHIFT | Qt::Key_S}),
                FileAction::SaveAs, isIdle);
        addFile("saveCopy", tr("Sa&ve a Copy…"), {Qt::Key_F12}, FileAction::SaveCopy, isIdle);
    }
    addFile("exportPdf", tr("&Export as PDF…"), {Qt::CTRL | Qt::SHIFT | Qt::Key_F12}, FileAction::ExportPdf,
            isIdle)
        .startsGroup = true;
    addFile("print", tr("&Print…"), keysFor(QKeySequence::Print, {Qt::CTRL | Qt::Key_P}), FileAction::Print,
            isIdle);
}

void ActionRegistry::readRecent() {
    const QStringList files = recentFiles();
    if (files == recentShown_)
        return;
    recentShown_ = files;
    action("openRecent")->setEnabled(!files.isEmpty());
    recent_->clear();
    for (int number = 1; const QString& path : files) {
        QString name = tr("%1 (in %2)").arg(shownName(path), QFileInfo(path).dir().dirName());
        name.replace(QChar('&'), QLatin1String("&&"));
        const QString text = number < 10 ? QStringLiteral("&%1 %2").arg(number).arg(name) : name;
        recent_->addAction(text, this, [this, path] { Q_EMIT recentFileWanted(path); });
        ++number;
    }
}

void ActionRegistry::setWriting(bool isWriting) {
    isWriting_ = isWriting;
    showState();
}

} // namespace de

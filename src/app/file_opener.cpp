#include "app/file_opener.h"

#include "app/linked_pictures.h"
#include "platform/image_decoder.h"

#include <QFileInfo>

#include <utility>

namespace de {

namespace {

Result<OpenedFile> readOnce(const FileTools& tools, const QString& path, FileSource& source,
                            const CancelToken& cancel) {
    const auto format = recognizeFormat(source, QFileInfo(path).suffix().toStdString());
    if (!format)
        return format.error();
    // An unknown one goes to the reader for text, which refuses what is none.
    const FileFormat known = format.value().value_or(FileFormat::Text);
    auto content = tools.import(known, source, tools.limits, cancel, picturesBeside(path, cancel));
    if (!content)
        return content.error();
    auto stamp = source.stamp(cancel);
    if (!stamp)
        return stamp.error();
    return OpenedFile{path, std::move(content).value(), std::move(stamp).value(), known};
}

Result<OpenedFile> readFile(const FileTools& tools, const QString& path, bool isChosen,
                            const CancelToken& cancel) {
    if (!isChosen && leadsToShare(path))
        return Error{ErrorCode::InvalidArgument,
                     "it is on a network share; open it with the menu File instead of dropping it",
                     {}};
    for (int i = 0; i < 3; ++i) {
        const auto source = FileSource::open(path, tools.limits.docxFile);
        if (!source)
            return source.error();
        auto file = readOnce(tools, path, *source.value(), cancel);
        if (cancel.stop_requested() || !source.value()->hasChanged())
            return file; // else also an error may come from the change
    }
    return Error{ErrorCode::InvalidArgument, "another program keeps changing it", {}};
}

// None: the memory did not suffice even for an error.
QString reasonOf(const std::optional<Result<OpenedFile>>& result) {
    if (!result)
        return QStringLiteral("out of memory");
    const Error& error = result->error();
    const QString message = QString::fromStdString(error.message);
    return error.code == ErrorCode::LimitExceeded
               ? FileOpener::tr("it is larger than Editions can open (%1)").arg(message)
               : message;
}

} // namespace

FileOpener::FileOpener(FileTools tools, QObject* parent) : QObject(parent), tools_(std::move(tools)) {}

void FileOpener::open(const QString& path, bool isChosen) {
    waiting_.push_back({QFileInfo(path).absoluteFilePath(), isChosen});
    if (current_.path.isEmpty()) // else it is still working, or telling about the last one
        next();
}

void FileOpener::cancel() {
    waiting_.clear();
    stop_.request_stop();
}

void FileOpener::next() {
    current_ = waiting_.empty() ? Wanted() : std::move(waiting_.front());
    if (!waiting_.empty())
        waiting_.erase(waiting_.begin());
    if (current_.path.isEmpty()) {
        Q_EMIT changed();
        return;
    }
    stop_ = {};
    const auto result = std::make_shared<std::optional<Result<OpenedFile>>>();
    job_.start(
        [result, tools = tools_, wanted = current_, cancel = stop_.get_token()](const std::stop_token&) {
            result->emplace(readFile(tools, wanted.path, wanted.isChosen, cancel));
        },
        [this, result, cancel = stop_.get_token()] {
            if (!cancel.stop_requested()) { // whatever else has happened
                if (*result && (*result)->ok())
                    Q_EMIT opened(std::make_shared<const OpenedFile>(std::move(**result).value()));
                else
                    Q_EMIT failed(current_.path, reasonOf(*result));
            }
            next();
        });
    Q_EMIT changed();
}

} // namespace de

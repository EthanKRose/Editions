#pragma once

#include "core/model/inline.h"
#include "platform/background_job.h"
#include "platform/image_source.h"

#include <QImage>
#include <QObject>
#include <QSize>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>

namespace de {

// The pictures of one window (docs/SPEC.md 12). Decodes them on a thread, in the size that is needed, and
// keeps the ones used last, up to a limit. They are found by the content of their bytes, so a picture that
// is in the document twice is decoded once, and none belongs to a version of the document.
//
// For the thread of the user interface. Destroying it stops a decoder that is at work.
class ImageStore : public QObject, public ImageSource {
    Q_OBJECT

public:
    explicit ImageStore(QObject* parent = nullptr, std::size_t mostBytes = std::size_t{256} * 1024 * 1024);

    // Before a page is painted because it is new or has changed. What was asked for last is decoded first,
    // but what is painted ahead, out of sight, comes after all else. Not before the place of one picture is
    // painted because of imageReady(): that goes on with the paint before, or else there would be no end if
    // the pictures of a page do not fit in memory together.
    void beginPaint(bool isAhead = false);
    // If the picture is not there in this size, the answer is the largest one that is, if any, and
    // imageReady() follows, once for each paint. The picture is sure to be there only until that signal
    // returns, so what has to stay in sight must be painted then.
    Answer find(const Image& image, QSize pixels) override;

    // Forgets the pictures that are not decoded yet, except those that `isNeeded` somewhere.
    void dropWaiting(const std::function<bool(const Blob&)>& isNeeded);

    std::size_t bytes() const { return bytes_; } // that the pictures take

Q_SIGNALS:
    // find() has a better answer for the pictures with these bytes.
    void imageReady(const de::Blob& blob);

private:
    enum class State : std::uint8_t {
        Waiting, // to be decoded
        Kept,
        Gone, // it was shown in this paint, and had to make room
    };
    struct Entry {
        Blob blob;
        QSize size;
        std::uint64_t paint = 0, order = 0; // when it was used last, and when it was asked for first
        bool isAhead = false;
        State state = State::Waiting;
        QImage image; // null if it is not kept, or damaged
    };
    using Entries = std::multimap<std::size_t, Entry>; // by the hash of the bytes

    static std::size_t costOf(QSize size);
    QSize sizeFor(const Image& image, QSize pixels) const;
    Entries::iterator exact(const Blob& blob, QSize size);
    void trim();
    void decodeNext();
    void finish(const Blob& blob, QSize size, QImage image);

    std::size_t mostBytes_, bytes_ = 0;
    std::uint64_t paint_ = 0, order_ = 0;
    bool isAhead_ = false;
    Entries entries_;
    BackgroundJob job_;
};

} // namespace de

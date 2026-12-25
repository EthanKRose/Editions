#pragma once

#include "core/model/inline.h"
#include "io/base/cancel_token.h"
#include "platform/image_source.h"

#include <QImage>
#include <QSize>

#include <cstddef>
#include <map>
#include <set>

class QPainter;

namespace de {

// The pictures of pages that go to paper or to a PDF file: decoded at once, on the thread of the caller. The
// painter must outlive it.
//
// Qt writes the very same QImage only once, so those of earlier pages are kept.
class PrintedImages : public ImageSource {
public:
    PrintedImages(QPainter& painter, CancelToken cancel);

    Answer find(const Image& image, QSize pixels) override;
    bool isDamaged(const Image& image) const { return damaged_.contains(image.blob.hash()); }

private:
    struct Kept {
        Blob blob;
        QSize pixels;
        bool isExact = false;
        QImage image; // null: it cannot be read
    };
    QPainter& painter_;
    CancelToken cancel_;
    std::multimap<std::size_t, Kept> kept_; // by the hash of the bytes
    std::set<std::size_t> damaged_;
    qsizetype bytes_ = 0;
};

} // namespace de

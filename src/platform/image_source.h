#pragma once

#include "core/model/inline.h"

#include <QImage>
#include <QSize>

namespace de {

// Where a PagePainter gets the pictures from. The window has an ImageStore, which decodes them on a thread;
// paper would have a source that decodes at once and ignores the size.
class ImageSource {
public:
    struct Answer {
        QImage image;           // of any size; null: there is none yet
        bool isDamaged = false; // and there never will be
    };

    ImageSource() = default;
    virtual ~ImageSource() = default;
    ImageSource(const ImageSource&) = delete;
    ImageSource(ImageSource&&) = delete;
    ImageSource& operator=(const ImageSource&) = delete;
    ImageSource& operator=(ImageSource&&) = delete;

    // `pixels` is how many the whole picture takes on the device, also what is cropped away.
    virtual Answer find(const Image& image, QSize pixels) = 0;
};

} // namespace de

#pragma once

#include "core/model/document.h"
#include "platform/page_painter.h"

#include <QWidget>

#include <memory>
#include <utility>
#include <vector>

namespace de {

class TextShaper;

// Shows a few paragraphs as they would look in a document, with the same layout and painter as its pages.
class LookPreview : public QWidget {
    Q_OBJECT

public:
    // On paper of this width in points, which is made to fit. The document gives the styles and lists.
    LookPreview(const Document& document, double paperWidth, QWidget* parent = nullptr);
    ~LookPreview() override;
    LookPreview(const LookPreview&) = delete;
    LookPreview(LookPreview&&) = delete;
    LookPreview& operator=(const LookPreview&) = delete;
    LookPreview& operator=(LookPreview&&) = delete;

    // A paragraph of text in one look. What the properties do not say comes from the document.
    struct Sample {
        QString text;
        ParagraphProps paragraph;
        RunProps run;
    };
    void show(const Document& document, const std::vector<Sample>& samples);
    void show(const std::vector<Sample>& samples) { show(document_, samples); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Document document_;
    double paperWidth_;
    std::unique_ptr<TextShaper> shaper_;
    PagePainter painter_;
    Ref<PageLayout> page_; // null before the first show()
};

} // namespace de

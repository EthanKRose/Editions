#pragma once

#include "io/base/loss_report.h"
#include "io/docx/docx_reading.h"
#include "io/docx/prop_draft.h"
#include "io/docx/property_readers.h"
#include "io/docx/theme_fonts.h"

#include <optional>
#include <span>
#include <utility>

namespace de {

// Internal to the .docx exporter: what the drafts of one document share. It reads them again to tell what an
// element would mean with the attributes that were kept (SPEC 8.4).
class PropWriting {
public:
    // The theme is that of the original file; `isNew`: there is none. The report must outlive this.
    PropWriting(ThemeFonts theme, bool isNew, LossReport& report);

    bool isNew() const { return isNew_; }
    LossReport& report() { return report_; }

    // To read kept content again. Without relationships and styles.
    PartReading& scratch();

    // All of the properties, into their element.
    template <class P, auto Rules> void fill(PropDraft& draft, const P& props) {
        draft.children(Rules(), props);
        if (props.unknown.elements.empty() && props.unknown.attributes.empty())
            return;
        std::optional<P> plain;
        draft.addKept(props.unknown, [&](const PropDraft& other) {
            if (!plain)
                plain = readAgain<P, Rules>(draft);
            return readAgain<P, Rules>(other) == *plain;
        });
    }

private:
    template <class P, auto Rules> P readAgain(const PropDraft& draft) {
        const XmlDocument xml = parsed(draft);
        P result;
        PropElement all(xml.root().firstChild(), part_, result.unknown);
        all.children(Rules(), result);
        result.unknown = {};
        return result;
    }
    XmlDocument parsed(const PropDraft& draft);

    bool isNew_;
    LossReport& report_;
    OpcPackage package_;
    Limits limits_;
    CancelToken never_;
    DocxReading reading_;
    PartReading part_;
};

template <class P, auto Rules> void PropDraft::addProps(std::string_view name, const P& props) {
    PropDraft& element = add(name, &placeIn<Rules>);
    writing_->fill<P, Rules>(element, props);
}

} // namespace de

#include "io/docx/prop_writing.h"

#include <cassert>
#include <span>

namespace de {

PropWriting::PropWriting(ThemeFonts theme, bool isNew, LossReport& report)
    : isNew_(isNew), report_(report), reading_{package_, limits_, never_}, part_(reading_, Part{}) {
    reading_.theme = std::move(theme);
}

PartReading& PropWriting::scratch() {
    reading_.report = {};
    reading_.kept = 0;
    reading_.inlines = 0;
    return part_;
}

XmlDocument PropWriting::parsed(const PropDraft& draft) {
    scratch();
    XmlWriter out;
    out.start("w:around");
    out.attribute("xmlns:w", wordUri);
    out.start("w:x"); // the draft may be empty
    draft.writeAttributes(out);
    draft.writeChildren(out, [](const OpaqueXml& kept) { return kept.xml; });
    out.end();
    out.end();
    const std::string xml = out.finish();
    auto result = XmlDocument::parse(std::as_bytes(std::span(xml)), limits_);
    if (!result) // only if kept XML goes beyond a limit where it is put
        throw ReadingStopped(result.error());
    return std::move(result).value();
}

} // namespace de

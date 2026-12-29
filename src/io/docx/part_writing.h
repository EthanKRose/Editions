#pragma once

#include "core/model/revisions.h"
#include "io/docx/docx_writing.h"
#include "io/docx/xml_writer.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace de {

// Internal to the .docx exporter: one part with text while it is written anew.
class PartWriting {
public:
    PartWriting(DocxWriting& whole, std::string partName);

    DocxWriting& document;
    std::string name;
    XmlWriter out;

    // The ID of the relationship of this part to the target, which is made if there is none. An internal
    // target is the name of a part. `preferred` is taken if it is right or free.
    std::string relationshipTo(std::string_view type, std::string_view target, bool isExternal,
                               std::string_view preferred = {});
    // Whether a link can still have a relationship: a file may only have so many.
    bool hasRoomForLink(std::string_view address) const;
    // Kept content as it is right here: with the relationships of this part, and with IDs of its own.
    std::string xmlOf(const OpaqueXml& kept);
    void raw(const OpaqueXml& kept);
    // The same for something else that names relationships in it.
    void repair(const XmlElement& root, const std::vector<RelationshipRef>& relationships);

    // What wraps around content: a content control or its like. If the content has another text than in the
    // file, it is not bound to other data any more.
    void startShell(const OpaqueXml& shell);
    void endShell();

    // For the element opened last: w:id, w:author and the time, with what was kept of a change or a comment.
    void writeInfo(const RevisionInfo& info) {
        writeInfo(document.newId(), info.author, info.dateText, info.unknown);
    }
    void writeInfo(const std::string& id, const std::u16string& author, const std::string& date,
                   const UnknownProps& unknown);

    // An element such as w:pPr, with its tracked change. The two functions write what else is in it, in front
    // of the properties and behind them.
    template <class P, auto Rules, class First, class Last>
    void writeProps(std::string_view element, const Ref<P>& props, const Ref<PropsChange<P>>& change,
                    const First& first, const Last& last, bool isRequired = false) {
        const PropDraft& draft = document.draftOf<P, Rules>(props);
        const auto xml = [this](const OpaqueXml& kept) { return xmlOf(kept); };
        const std::string tag = "w:" + std::string(element);
        out.start(tag);
        draft.writeAttributes(out);
        first();
        draft.writeChildren(out, xml);
        last();
        if (change) {
            const PropDraft& old = document.draftOf<P, Rules>(change->old);
            out.start(tag + "Change");
            writeInfo(*change->info);
            out.start(tag); // also if it is empty
            old.writeAttributes(out);
            old.writeChildren(out, xml);
            out.end();
            out.end();
        }
        if (isRequired)
            out.end();
        else
            out.endOrDrop();
    }

    // Puts the part into the package. Relationships to headers, pictures and links that nothing here names
    // go, and so do all that something named when the file was opened and nothing names any more.
    void finish(std::string contentType);

private:
    struct Shell {
        std::string head, tail;
        std::string freeHead;              // without what binds it to other data. Empty: it is not bound
        std::vector<std::string> bindings; // the names of those of them whose loss is told
        std::size_t rest = 0;              // in what is written: behind the name and the declarations
        std::size_t content = 0;           // and behind the head
        const OpaqueXml* kept = nullptr;
    };

    Shell shellOf(const OpaqueXml& kept);
    // The IDs of relationships of this part that its XML names, the original one or the new one.
    std::unordered_set<std::string> idsIn(const XmlElement& root) const;
    void removeUnnamed(std::string_view written);
    // The same for all ways to write one target.
    static std::string keyOf(std::string_view type, std::string_view target, bool isExternal);

    std::vector<Relationship> relationships_;
    std::unordered_map<std::string, std::vector<std::string>> idsByTarget_; // by keyOf()
    std::unordered_set<std::string> ids_;                                   // of all
    std::unordered_set<std::string> used_;                                  // that something names
    std::uint64_t lastId_ = 1;
    std::vector<Shell> shells_;
};

// The time in UTC as Word writes it beside that: in the zone of this computer, but with the same Z behind it.
// Another text stays as it is.
std::string localTimeOf(const std::string& utc);

// The target of a link as a file may say it: without characters that Word takes for damage, and as a file:
// address if it is a path with a drive or a server. Such an address stays as it is.
std::string addressInFile(std::string_view address);

} // namespace de

#pragma once

#include "core/commands/format.h"
#include "core/edit/editor.h"
#include "core/model/document.h"
#include "platform/background_job.h"

#include <QObject>

#include <cstddef>
#include <optional>

namespace de {

// Keeps how the selection of an editor looks, for controls to show. That of a long selection takes time in
// proportion to it, so a thread of its own reads it, and until then the look before stays. No key waits for
// more than `most` pieces of text and paragraphs.
class LookReader : public QObject {
    Q_OBJECT

public:
    static constexpr std::size_t most = 500;

    explicit LookReader(Editor& editor, QObject* parent = nullptr) : QObject(parent), editor_(editor) {}

    const TextLook& look() const { return look_; }
    // After anything has happened. The look is up to date then, unless lookChanged() comes later.
    void refresh();

Q_SIGNALS:
    void lookChanged();

private:
    struct Seen { // what the look depends on: parts of one version are equal if they are the same object
        Selection selection;
        Ref<RunProps> typingProps;
        Ref<StoryMap> stories;
        Ref<StyleSheet> styles;
        Ref<Numbering> numbering;
        bool tracking = false;
        bool operator==(const Seen&) const = default;
    };
    void read(); // on the thread

    Editor& editor_;
    std::optional<Seen> seen_, reading_;
    TextLook look_;
    BackgroundJob job_; // the last member, so that it ends first
};

} // namespace de

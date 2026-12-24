#include "app/look_reader.h"

#include <memory>
#include <stop_token>
#include <string>
#include <utility>

namespace de {

void LookReader::refresh() {
    const EditContext context = editor_.context();
    Seen now{context.selection,       context.typingProps,        context.document.stories,
             context.document.styles, context.document.numbering, context.tracking};
    if (seen_ == now)
        return;
    seen_ = std::move(now);
    std::size_t asked = 0;
    if (std::optional<TextLook> look = textLookOf(context, [&asked] { return ++asked <= most; })) {
        look_ = *std::move(look);
    } else if (!job_.isRunning()) { // else it goes on with this when it is done
        read();
    }
}

void LookReader::read() {
    reading_ = seen_;
    struct Task {
        Document document;
        Selection selection;
        Ref<RunProps> typingProps;
        bool tracking = false;
        std::optional<TextLook> look = {};
    };
    const EditContext context = editor_.context();
    const auto task = std::make_shared<Task>(
        Task{context.document, context.selection, context.typingProps, context.tracking});
    job_.start(
        [task](const std::stop_token& stop) {
            const std::u16string author;
            const Clock clock;
            const WallClock wallClock;
            IdSource ids;
            task->look = textLookOf({task->document, task->selection, task->tracking, author, clock, ids,
                                     task->typingProps, wallClock},
                                    [&stop] { return !stop.stop_requested(); });
        },
        [this, task] {
            if (reading_ != seen_) {
                seen_.reset();
                refresh(); // what is selected by now may be short
            } else if (task->look) {
                look_ = *std::move(task->look);
            }
            if (!job_.isRunning())
                Q_EMIT lookChanged();
        });
}

} // namespace de

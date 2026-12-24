#include "platform/background_job.h"

#include <utility>

namespace de {

BackgroundJob::BackgroundJob(QObject* parent) : QObject(parent) {
    connect(
        this, &BackgroundJob::finished, this,
        [this] {
            thread_.join();             // which also tells the thread sanitizer that the signal came before
            std::exchange(done_, {})(); // it may start the next one
        },
        Qt::QueuedConnection);
}

void BackgroundJob::start(Work work, std::function<void()> done) {
    done_ = std::move(done);
    thread_ = std::jthread([this, work = std::move(work)](const std::stop_token& stop) {
        try {
            work(stop);
        } catch (...) { // NOLINT(bugprone-empty-catch): `done` sees that there is no result
        }
        Q_EMIT finished(QPrivateSignal());
    });
}

} // namespace de

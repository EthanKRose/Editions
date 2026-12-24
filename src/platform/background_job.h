#pragma once

#include <QObject>

#include <functional>
#include <stop_token>
#include <thread>

namespace de {

// Work on a thread of its own, one piece at a time. For the thread of this object, which has an event loop.
//
// Destroying it requests a stop and waits for the work, which has to look at its token. Then `done` never
// comes.
class BackgroundJob : public QObject {
    Q_OBJECT

public:
    using Work = std::function<void(const std::stop_token&)>;

    explicit BackgroundJob(QObject* parent = nullptr);

    bool isRunning() const { return thread_.joinable(); }
    // Not while it runs. What `work` has written, `done` can read: it comes on the thread of this object,
    // also if the work has thrown, which is swallowed. If it throws itself, as no thread can be made, nothing
    // has begun.
    void start(Work work, std::function<void()> done);

Q_SIGNALS:
    // Comes from the thread of the work.
    void finished(QPrivateSignal);

private:
    std::function<void()> done_;
    std::jthread thread_; // the last member, so that it ends first
};

} // namespace de

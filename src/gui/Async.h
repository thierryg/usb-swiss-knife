/// @file Async.h
/// Work outside of the thread of the interface.
#pragma once

#include <QCoreApplication>
#include <QPointer>
#include <QThreadPool>

#include <atomic>
#include <memory>

namespace usk {

/// Runs `work` in the thread pool, then `done(result)` in the thread of the interface.
///
/// `done` is not called when `context` was destroyed in the meantime, so a page can be closed
/// while a program is still running. main() waits for the pool before it destroys the services.
template <typename Work, typename Done> void runAsync(QObject* context, Work work, Done done)
{
    QThreadPool::globalInstance()->start([guard = QPointer<QObject>(context), work, done] {
        auto result = std::make_shared<decltype(work())>(work());
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [guard, result, done]() mutable {
                if (guard) {
                    done(std::move(*result));
                }
            },
            Qt::QueuedConnection);
    });
}

/// Cancellation flag shared by the interface and a task.
using CancelFlag = std::shared_ptr<std::atomic<bool>>;
[[nodiscard]] inline CancelFlag createCancelFlag()
{
    return std::make_shared<std::atomic<bool>>(false);
}

} // namespace usk

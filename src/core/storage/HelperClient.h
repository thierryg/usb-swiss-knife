/// @file HelperClient.h
/// Communication with the privileged helper.
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/storage/StorageRequest.h"

#include <QObject>
#include <QProcess>

namespace usk {

/// Starts the helper with pkexec, sends one request and follows its execution (Proxy).
///
/// The protocol is one JSON object per line. The request goes to the standard input, which stays
/// open: closing it cancels the operation. The user cannot send a signal to a process of root,
/// so this is also what happens when the interface stops.
class HelperClient final : public QObject
{
    Q_OBJECT

public:
    explicit HelperClient(const IProcessRunner& runner, QObject* parent = nullptr);
    ~HelperClient() override;

    /// Path of the installed helper, or of the one in the build directory.
    [[nodiscard]] static QString helperPath();

    [[nodiscard]] bool isRunning() const { return m_process.state() != QProcess::NotRunning; }
    /// Replaces the command that starts the helper, for the tests.
    void setCommand(QStringList command) { m_command = std::move(command); }

    void start(const usk::StorageRequest& request);
    void cancel();

signals:
    void planned(const QList<usk::Message>& steps);
    void stepStarted(int index);
    void progressed(double fraction, double bytesPerSecond);
    void logged(const usk::Message& message);
    void succeeded(const QJsonObject& data);
    void failed(const usk::Error& error);

private:
    void readEvents();
    void handle(const QJsonObject& event);
    void finish(const Error& error);

    const IProcessRunner& m_runner;
    QStringList m_command;
    QProcess m_process;
    QByteArray m_buffer;
    bool m_finished{true};
};

} // namespace usk

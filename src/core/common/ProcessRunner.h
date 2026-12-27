/// @file ProcessRunner.h
/// Execution of child processes, behind an interface so that tests can replace it.
#pragma once

#include "core/common/Result.h"

#include <QByteArray>
#include <QMap>
#include <QStringList>

#include <chrono>
#include <functional>

namespace usk {

/// Describes one child process. No shell is ever involved.
struct ProcessRequest
{
    QString program;
    QStringList arguments{};
    QByteArray input{}; ///< Written to the standard input, then the pipe is closed.
    std::chrono::milliseconds timeout{std::chrono::seconds{15}}; ///< Zero or less: no limit.
    std::function<bool()> cancelled{};                           ///< Polled while the process runs.
};

/// Result of a process that ran to completion.
struct ProcessOutput
{
    int exitCode{0};
    QByteArray standardOutput{};
    QByteArray standardError{};

    [[nodiscard]] bool succeeded() const { return exitCode == 0; }
    [[nodiscard]] QString text() const { return QString::fromUtf8(standardOutput); }
    [[nodiscard]] QString errorText() const { return QString::fromUtf8(standardError).trimmed(); }
};

/// Port through which the application starts other programs.
class IProcessRunner
{
public:
    virtual ~IProcessRunner() = default;

    /// Runs a process synchronously. An Error means that it could not start, crashed, was
    /// cancelled or timed out; a non-zero exit code is reported in the output.
    [[nodiscard]] virtual Result<ProcessOutput> run(const ProcessRequest& request) const = 0;

    /// Returns the absolute path of a program, or an empty string.
    [[nodiscard]] virtual QString findExecutable(const QString& name) const = 0;

    /// Runs a process and converts a non-zero exit code into an Error.
    [[nodiscard]] Result<ProcessOutput> runChecked(const ProcessRequest& request) const;
};

/// Production implementation based on QProcess. Safe to use from any thread.
class SystemProcessRunner final : public IProcessRunner
{
public:
    [[nodiscard]] Result<ProcessOutput> run(const ProcessRequest& request) const override;

    /// Searches the system directories first. /usr/sbin is not in the PATH of a regular user on
    /// Debian, and a program of the same name in the home directory must not win.
    [[nodiscard]] QString findExecutable(const QString& name) const override;
};

/// Directories that contain the system tools, in order of preference.
[[nodiscard]] const QStringList& systemProgramDirectories();

} // namespace usk

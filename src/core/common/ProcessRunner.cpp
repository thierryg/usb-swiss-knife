#include "core/common/ProcessRunner.h"

#include <QDeadlineTimer>
#include <QProcess>
#include <QStandardPaths>

#include <unistd.h>

namespace usk {

const QStringList& systemProgramDirectories()
{
    static const QStringList directories{"/usr/sbin", "/usr/bin", "/sbin", "/bin"};
    return directories;
}

QString SystemProcessRunner::findExecutable(const QString& name) const
{
    auto path = QStandardPaths::findExecutable(name, systemProgramDirectories());
    // Root only trusts the system directories.
    if (path.isEmpty() && ::geteuid() != 0) {
        path = QStandardPaths::findExecutable(name);
    }
    return path;
}

Result<ProcessOutput> SystemProcessRunner::run(const ProcessRequest& request) const
{
    const QString program = request.program.startsWith(u'/') ? request.program : findExecutable(request.program);
    if (program.isEmpty()) {
        return fail(ErrorCode::NotFound, {USK_TEXT("The program %1 is not installed."), {request.program}});
    }

    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    // The parsers expect untranslated messages.
    environment.insert("LC_ALL", "C.UTF-8");
    environment.remove("LANGUAGE");
    process.setProcessEnvironment(environment);
    process.start(program, request.arguments);
    if (!process.waitForStarted()) {
        return fail(ErrorCode::Process, {USK_TEXT("Cannot start %1."), {request.program}}, process.errorString());
    }
    process.write(request.input);
    process.closeWriteChannel();

    const auto limit = request.timeout.count();
    const QDeadlineTimer deadline = limit > 0 ? QDeadlineTimer(limit) : QDeadlineTimer(QDeadlineTimer::Forever);
    while (!process.waitForFinished(100)) {
        if (process.state() == QProcess::NotRunning) {
            break;
        }
        const bool stopped = request.cancelled && request.cancelled();
        if (!stopped && !deadline.hasExpired()) {
            continue;
        }
        process.terminate();
        if (!process.waitForFinished(2000)) {
            process.kill();
            process.waitForFinished(2000);
        }
        if (stopped) {
            return fail(ErrorCode::Cancelled, USK_TEXT("The operation was cancelled."));
        }
        return fail(ErrorCode::Timeout, {USK_TEXT("%1 did not finish within %2 seconds."),
                                         {request.program, QString::number(limit / 1000)}});
    }
    if (process.exitStatus() != QProcess::NormalExit) {
        return fail(ErrorCode::Process, {USK_TEXT("%1 terminated unexpectedly."), {request.program}},
                    QString::fromUtf8(process.readAllStandardError()).trimmed());
    }
    return ProcessOutput{process.exitCode(), process.readAllStandardOutput(), process.readAllStandardError()};
}

Result<ProcessOutput> IProcessRunner::runChecked(const ProcessRequest& request) const
{
    auto output = run(request);
    if (output && !output->succeeded()) {
        const auto text = output->errorText();
        return fail(ErrorCode::Process,
                    {USK_TEXT("%1 failed with exit code %2."), {request.program, QString::number(output->exitCode)}},
                    text.isEmpty() ? output->text().trimmed() : text);
    }
    return output;
}

} // namespace usk

/// @file main.cpp
/// Privileged helper. It runs as root, executes one request and exits.
///
/// Rules of this program:
///  - it accepts typed requests only, never a command or an option;
///  - it reads the state of the drives itself and trusts nothing that the interface says;
///  - it opens the files of the user with the rights of the user;
///  - it stops when its standard input is closed.
#include "core/storage/PlanExecutor.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>

#include <atomic>
#include <cstdio>
#include <iostream>
#include <optional>
#include <string>
#include <thread>

#include <pwd.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <syslog.h>
#include <unistd.h>

using namespace usk;

namespace {

constexpr size_t MAXIMUM_REQUEST = 1 << 20;
std::atomic_bool g_cancelled{false};

void send(const QJsonObject& event)
{
    const auto line = QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n';
    // A closed pipe means that the interface stopped. The operation is then cancelled.
    if (std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout) !=
            static_cast<size_t>(line.size()) ||
        std::fflush(stdout) != 0) {
        g_cancelled = true;
    }
}

/// Sends the events of the execution to the interface.
class JsonObserver final : public IOperationObserver
{
public:
    void planReady(const Plan& plan) override
    {
        QJsonArray steps;
        for (const auto& step : plan.steps) {
            steps << step.title.toJson();
        }
        send({{"event", "plan"}, {"steps", steps}});
    }
    void stepStarted(int index) override { send({{"event", "step"}, {"index", index}}); }
    void progress(double fraction, double speed) override
    {
        send({{"event", "progress"}, {"fraction", fraction}, {"speed", speed}});
    }
    void message(const Message& text) override { send({{"event", "message"}, {"text", text.toJson()}}); }
    bool isCancelled() const override { return g_cancelled; }
};

int finish(const Result<QJsonObject>& result)
{
    if (result) {
        send({{"event", "finished"}, {"success", true}, {"data", *result}});
        return 0;
    }
    const auto& error = result.error();
    send({{"event", "finished"},
          {"success", false},
          {"code", static_cast<int>(error.code)},
          {"error", error.message.toJson()},
          {"details", error.details}});
    return 1;
}

/// User who started the helper. pkexec and sudo set these variables themselves.
uid_t callingUser()
{
    for (const char* name : {"PKEXEC_UID", "SUDO_UID"}) {
        bool valid = false;
        const auto uid = qEnvironmentVariable(name).toUInt(&valid);
        if (valid) {
            return uid;
        }
    }
    return ::getuid();
}

/// The environment and the limits must not come from the user.
void harden()
{
    ::umask(0077);
    ::setenv("PATH", "/usr/sbin:/usr/bin:/sbin:/bin", 1);
    for (const char* name : {"LD_PRELOAD", "LD_LIBRARY_PATH", "IFS", "TMPDIR"}) {
        ::unsetenv(name);
    }
    const rlimit none{0, 0}; // A memory dump would contain the passphrases.
    ::setrlimit(RLIMIT_CORE, &none);
    ::signal(SIGPIPE, SIG_IGN);
    [[maybe_unused]] const int changed = ::chdir("/");
}

/// Reads the request byte by byte, so nothing after the first line is consumed.
std::optional<QByteArray> readRequest()
{
    QByteArray line;
    char character = 0;
    while (::read(STDIN_FILENO, &character, 1) == 1) {
        if (character == '\n') {
            return line;
        }
        line += character;
        if (line.size() > static_cast<qsizetype>(MAXIMUM_REQUEST)) {
            break;
        }
    }
    wipeBytes(line);
    return std::nullopt;
}

} // namespace

int main(int argc, char* argv[])
{
    harden();
    const QCoreApplication application(argc, argv);
    if (argc > 1) {
        std::cerr << "This program is started by USB Swiss Knife and accepts no argument.\n";
        return 2;
    }
    if (::geteuid() != 0) {
        std::cerr << "This program must be started by pkexec.\n";
        return 2;
    }
    auto line = readRequest();
    if (!line) {
        return finish(fail(ErrorCode::InvalidArgument, USK_TEXT("The request is not valid.")));
    }
    const auto request = StorageRequest::fromJson(QJsonDocument::fromJson(*line).object());
    wipeBytes(*line);
    if (!request) {
        return finish(std::unexpected(request.error()));
    }

    std::thread([] {
        char character = 0;
        while (::read(STDIN_FILENO, &character, 1) == 1) {
        }
        g_cancelled = true;
    }).detach();

    const uid_t user = callingUser();
    const auto description = QString("%1 on %2 (%3, serial %4) requested by uid %5")
                                 .arg(request->toJson()["operation"].toString(), request->device.node,
                                      request->device.vendorProduct, request->device.serial)
                                 .arg(user)
                                 .toUtf8();
    ::openlog("usb-swiss-knife-helper", LOG_PID, LOG_AUTHPRIV);
    ::syslog(LOG_NOTICE, "started: %s", description.constData());

    const SystemProcessRunner runner;
    const LsblkInventory inventory(runner);
    LinuxSystemPort system(user);
    JsonObserver observer;
    PlanExecutor executor(runner, inventory, system, observer);
    const auto result = executor.execute(*request);
    ::syslog(LOG_NOTICE, "%s: %s", result ? "succeeded" : "failed", description.constData());
    return finish(result);
}

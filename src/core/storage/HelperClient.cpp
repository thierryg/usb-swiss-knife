#include "core/storage/HelperClient.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

#include <unistd.h>

namespace usk {

HelperClient::HelperClient(const IProcessRunner& runner, QObject* parent) : QObject(parent), m_runner(runner)
{
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &HelperClient::readEvents);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finish(
                {ErrorCode::Process, {USK_TEXT("Cannot start %1."), {m_process.program()}}, m_process.errorString()});
        }
    });
    connect(&m_process, &QProcess::finished, this, [this](int code) {
        readEvents();
        if (m_finished) {
            return;
        }
        // 126: the dialog was closed. 127: the authentication failed.
        if (code == 126 || code == 127) {
            finish({ErrorCode::Denied, USK_TEXT("The authentication was refused or cancelled."),
                    QString::fromUtf8(m_process.readAllStandardError()).trimmed()});
        } else {
            finish({ErrorCode::Process, USK_TEXT("The privileged helper stopped unexpectedly."),
                    QString::fromUtf8(m_process.readAllStandardError()).trimmed()});
        }
    });
}

HelperClient::~HelperClient()
{
    disconnect(&m_process, nullptr, this, nullptr);
    if (isRunning()) {
        m_process.closeWriteChannel(); // The helper stops cleanly.
        m_process.waitForFinished(10'000);
    }
}

QString HelperClient::helperPath()
{
    const auto local = QCoreApplication::applicationDirPath() + "/usb-swiss-knife-helper";
    return QFileInfo::exists(local) ? local : QStringLiteral(USK_HELPER_PATH);
}

void HelperClient::start(const StorageRequest& request)
{
    if (isRunning()) {
        emit failed({ErrorCode::Conflict, USK_TEXT("Another operation is in progress.")});
        return;
    }
    m_finished = false;
    m_buffer.clear();
    if (const auto valid = request.validate(); !valid) {
        finish(valid.error());
        return;
    }
    QStringList command = m_command;
    if (command.isEmpty()) {
        const auto helper = helperPath();
        if (!QFileInfo::exists(helper)) {
            finish({ErrorCode::NotFound, {USK_TEXT("The program %1 is not installed."), {helper}}});
            return;
        }
        if (::geteuid() != 0) {
            const auto pkexec = m_runner.findExecutable("pkexec");
            if (pkexec.isEmpty()) {
                finish({ErrorCode::NotFound, {USK_TEXT("The program %1 is not installed."), {"pkexec"}}});
                return;
            }
            command << pkexec;
        }
        command << helper;
    }
    m_process.start(command.takeFirst(), command);
    auto line = QJsonDocument(request.toJson()).toJson(QJsonDocument::Compact) + '\n';
    m_process.write(line);
    wipeBytes(line);
}

void HelperClient::cancel()
{
    m_process.closeWriteChannel();
}

void HelperClient::readEvents()
{
    m_buffer += m_process.readAllStandardOutput();
    for (auto end = m_buffer.indexOf('\n'); end >= 0; end = m_buffer.indexOf('\n')) {
        const auto event = QJsonDocument::fromJson(m_buffer.left(end)).object();
        m_buffer.remove(0, end + 1);
        handle(event);
    }
}

void HelperClient::handle(const QJsonObject& event)
{
    const auto name = event["event"].toString();
    if (name == "plan") {
        QList<Message> steps;
        for (const auto& step : event["steps"].toArray()) {
            steps << Message::fromJson(step.toObject());
        }
        emit planned(steps);
    } else if (name == "step") {
        emit stepStarted(event["index"].toInt());
    } else if (name == "progress") {
        emit progressed(event["fraction"].toDouble(), event["speed"].toDouble());
    } else if (name == "message") {
        emit logged(Message::fromJson(event["text"].toObject()));
    } else if (name == "finished" && !m_finished) {
        m_finished = true;
        m_process.closeWriteChannel();
        if (event["success"].toBool()) {
            emit succeeded(event["data"].toObject());
        } else {
            emit failed({static_cast<ErrorCode>(event["code"].toInt()), Message::fromJson(event["error"].toObject()),
                         event["details"].toString()});
        }
    }
}

void HelperClient::finish(const Error& error)
{
    if (!m_finished) {
        m_finished = true;
        emit failed(error);
    }
}

} // namespace usk

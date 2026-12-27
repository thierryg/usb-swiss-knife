/// @file Fakes.h
/// Test doubles for the hardware and the system.
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/media/CameraTypes.h"
#include "core/storage/BlockInventory.h"
#include "core/storage/PlanExecutor.h"
#include "core/storage/SystemPort.h"
#include "core/usb/DeviceClassifier.h"
#include "core/usb/UsbInventory.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <QMutex>
#include <QTemporaryDir>

#include <ostream>

namespace usk {

inline void PrintTo(const Error& error, std::ostream* stream)
{
    *stream << error.english().toStdString();
}

/// Message of an error, for the assertions: ASSERT_TRUE(result) << why(result).
template <typename T> std::string why(const Result<T>& result)
{
    return result ? "no error" : result.error().english().toStdString();
}

/// Answers the commands with prepared outputs, and records them.
class FakeRunner final : public IProcessRunner
{
public:
    /// The answer for each command line that starts with this text. The longest text wins.
    void answer(const QString& prefix, const QByteArray& output, int exitCode = 0, const QByteArray& error = {})
    {
        m_answers[prefix] = {exitCode, output, error};
    }
    void onRun(std::function<void(const ProcessRequest&)> callback) { m_callback = std::move(callback); }
    void setMissing(const QStringList& programs) { m_missing = programs; }

    Result<ProcessOutput> run(const ProcessRequest& request) const override
    {
        const QMutexLocker lock(&m_mutex);
        m_requests << request;
        if (m_callback) {
            m_callback(request);
        }
        if (m_missing.contains(request.program)) {
            return fail(ErrorCode::NotFound, {"The program %1 is not installed.", {request.program}});
        }
        const auto line = (QStringList{request.program} + request.arguments).join(' ');
        ProcessOutput output;
        qsizetype best = -1;
        for (auto it = m_answers.cbegin(); it != m_answers.cend(); ++it) {
            if (line.startsWith(it.key()) && it.key().size() > best) {
                best = it.key().size();
                output = *it;
            }
        }
        return output;
    }
    QString findExecutable(const QString& name) const override
    {
        return m_missing.contains(name) ? QString() : "/usr/bin/" + name;
    }
    [[nodiscard]] QStringList lines() const
    {
        const QMutexLocker lock(&m_mutex);
        QStringList list;
        for (const auto& request : m_requests) {
            list << (QStringList{request.program} + request.arguments).join(' ');
        }
        return list;
    }
    [[nodiscard]] QList<ProcessRequest> requests() const { return m_requests; }

private:
    mutable QMutex m_mutex;
    mutable QList<ProcessRequest> m_requests;
    QMap<QString, ProcessOutput> m_answers;
    QStringList m_missing;
    std::function<void(const ProcessRequest&)> m_callback;
};

class FakeUsbInventory final : public IUsbInventory
{
public:
    QList<UsbDevice> list;
    QList<UsbDevice> devices() const override { return list; }
};

class FakeBlockInventory final : public IBlockInventory
{
public:
    QList<Drive> list;
    std::optional<Error> error;
    mutable int calls{0};
    std::function<void(int call)> onCall; ///< Can change the list between two calls.
    Result<QList<Drive>> drives() const override
    {
        ++calls;
        if (onCall) {
            onCall(calls);
        }
        return error ? Result<QList<Drive>>(std::unexpected(*error)) : list;
    }
};

class MockSystemPort : public ISystemPort
{
public:
    MOCK_METHOD(Result<Guard>, lockDrive, (const QString&), (override));
    MOCK_METHOD(Status, unmount, (const QString&), (override));
    MOCK_METHOD(Result<Mount>, mountVolume, (const QString&, const QString&), (override));
    MOCK_METHOD(Result<Mount>, mountImage, (const FileDescriptor&), (override));
    MOCK_METHOD(Result<FileDescriptor>, openAsUser, (const QString&, Access), (override));
    MOCK_METHOD(Result<Mount>, createKeyFile, (const Secret&), (override));
    MOCK_METHOD(uid_t, userId, (), (const, override));
    MOCK_METHOD(gid_t, groupId, (), (const, override));
    MOCK_METHOD(bool, nodeExists, (const QString&), (const, override));
};

class RecordingObserver final : public IOperationObserver
{
public:
    QStringList steps;
    QStringList messages;
    int cancelAfter{-1}; ///< Number of steps before the cancellation.
    int started{0};
    double last{0};
    void planReady(const Plan& plan) override
    {
        for (const auto& step : plan.steps) {
            steps << step.title.english();
        }
    }
    void stepStarted(int) override { ++started; }
    void progress(double fraction, double) override { last = fraction; }
    void message(const Message& text) override { messages << text.english(); }
    bool isCancelled() const override { return cancelAfter >= 0 && started >= cancelAfter; }
};

/// Camera that shows a test pattern through a pipe, so the notifier of the page works.
class FakeCamera final : public ICamera
{
public:
    explicit FakeCamera(CameraInfo info);
    ~FakeCamera() override;
    const CameraInfo& info() const override { return m_info; }
    QList<CameraControl> controls() const override;
    Status setControl(quint32 id, int value) override;
    Status start(quint32 fourcc, int width, int height, double rate) override;
    void stop() override { m_running = false; }
    int descriptor() const override { return m_pipe[0]; }
    Result<QImage> frame() override;

private:
    CameraInfo m_info;
    int m_pipe[2]{-1, -1};
    bool m_running{false};
    QSize m_size;
    int m_brightness{128};
};

class FakeCameraProvider final : public ICameraProvider
{
public:
    QList<CameraInfo> list;
    QList<CameraInfo> cameras() const override { return list; }
    Result<std::unique_ptr<ICamera>> open(const QString& node) const override;
};

/// "sdz" with a FAT32 partition and a LUKS partition, connected to the port 3-2.1.
[[nodiscard]] Drive sampleDrive(quint64 size = 32'000'000'000ULL);
/// A computer with hubs and one device of each main kind.
[[nodiscard]] QList<UsbDevice> sampleDevices();
[[nodiscard]] QList<CameraInfo> sampleCameras();
[[nodiscard]] UsbDevice device(const QString& id, quint16 vendor, quint16 product, const QString& name,
                               const QList<UsbInterface>& interfaces, double speed = 480);
[[nodiscard]] UsbInterface interface(int classCode, int subclass, int protocol, const QString& driver, int number = 0);
/// Writes a file and creates its directories.
void writeFile(const QString& path, const QByteArray& content);

} // namespace usk

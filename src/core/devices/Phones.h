/// @file Phones.h
/// Android and Apple devices.
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/common/Result.h"
#include "core/devices/DeviceReport.h"

namespace usk {

/// State of an Android device for ADB.
struct AdbDevice
{
    QString serial;
    QString state; ///< "device", "unauthorized", "offline", "recovery"...
    QString model{};
};

/// Information and actions through ADB (Adapter of the program adb).
class AndroidBridge
{
public:
    explicit AndroidBridge(const IProcessRunner& runner) : m_runner(runner) {}

    [[nodiscard]] Result<QList<AdbDevice>> devices() const;
    [[nodiscard]] Result<DeviceReport> describe(const QString& serial) const;
    /// PNG image of the screen.
    [[nodiscard]] Result<QByteArray> screenshot(const QString& serial) const;
    /// Installs an application package.
    [[nodiscard]] Status install(const QString& serial, const QString& package) const;

    [[nodiscard]] static QList<AdbDevice> parseDevices(const QString& text);
    [[nodiscard]] static QMap<QString, QString> parseProperties(const QString& text);

private:
    [[nodiscard]] Result<ProcessOutput> shell(const QString& serial, const QStringList& command) const;

    const IProcessRunner& m_runner;
};

/// Information and pairing through libimobiledevice (Adapter).
class AppleBridge
{
public:
    explicit AppleBridge(const IProcessRunner& runner) : m_runner(runner) {}

    [[nodiscard]] Result<QStringList> devices() const;
    [[nodiscard]] Result<DeviceReport> describe(const QString& identifier) const;
    /// Asks the user of the telephone to trust the computer.
    [[nodiscard]] Status pair(const QString& identifier) const;

    /// Parses "Key: value" lines.
    [[nodiscard]] static QMap<QString, QString> parseInfo(const QString& text);

private:
    const IProcessRunner& m_runner;
};

} // namespace usk

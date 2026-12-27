#include "core/devices/Phones.h"

#include "core/common/Units.h"

#include <QRegularExpression>

namespace usk {
namespace {

/// Identifiers come from the device, and they are arguments of a command.
bool isSafeIdentifier(const QString& text)
{
    static const QRegularExpression pattern("^[A-Za-z0-9][A-Za-z0-9._:-]*$");
    return pattern.match(text).hasMatch();
}

std::unexpected<Error> unknownDevice()
{
    return fail(ErrorCode::InvalidArgument, USK_TEXT("The identifier of the device is not valid."));
}

} // namespace

QList<AdbDevice> AndroidBridge::parseDevices(const QString& text)
{
    QList<AdbDevice> devices;
    for (const auto& line : text.split(u'\n')) {
        const auto parts = line.simplified().split(u' ');
        if (parts.size() < 2 || line.startsWith("List of") || line.startsWith(u'*')) {
            continue;
        }
        AdbDevice device{parts[0], parts[1]};
        for (const auto& part : parts) {
            if (part.startsWith("model:")) {
                device.model = part.mid(6).replace(u'_', u' ');
            }
        }
        devices << device;
    }
    return devices;
}

QMap<QString, QString> AndroidBridge::parseProperties(const QString& text)
{
    static const QRegularExpression pattern(R"(^\[([^\]]+)\]: \[(.*)\]\s*$)", QRegularExpression::MultilineOption);
    QMap<QString, QString> properties;
    auto matches = pattern.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        properties[match.captured(1)] = match.captured(2);
    }
    return properties;
}

Result<ProcessOutput> AndroidBridge::shell(const QString& serial, const QStringList& command) const
{
    return m_runner.runChecked({"adb", QStringList{"-s", serial, "shell"} + command});
}

Result<QList<AdbDevice>> AndroidBridge::devices() const
{
    const auto output = m_runner.runChecked({"adb", {"devices", "-l"}});
    return output ? Result<QList<AdbDevice>>(parseDevices(output->text())) : std::unexpected(output.error());
}

Result<DeviceReport> AndroidBridge::describe(const QString& serial) const
{
    if (!isSafeIdentifier(serial)) {
        return unknownDevice();
    }
    const auto output = shell(serial, {"getprop"});
    if (!output) {
        return std::unexpected(output.error());
    }
    const auto properties = parseProperties(output->text());
    const auto property = [&](const char* name) { return properties.value(name); };

    ReportSection system{USK_TEXT("Android")};
    system.add(USK_TEXT("Manufacturer"), property("ro.product.manufacturer"));
    system.add(USK_TEXT("Model"), property("ro.product.model"));
    system.add(USK_TEXT("Version"), property("ro.build.version.release"));
    system.add(USK_TEXT("API level"), property("ro.build.version.sdk"));
    system.add(USK_TEXT("Security update"), property("ro.build.version.security_patch"));
    system.add(USK_TEXT("Build"), property("ro.build.display.id"));
    system.add(USK_TEXT("Processor"), property("ro.product.cpu.abi"));
    system.add(USK_TEXT("Encryption"), property("ro.crypto.state"));
    system.add(USK_TEXT("Boot verification"), property("ro.boot.verifiedbootstate"));

    ReportSection state{USK_TEXT("State")};
    if (const auto battery = shell(serial, {"dumpsys", "battery"})) {
        const auto values = AppleBridge::parseInfo(battery->text());
        if (values.contains("level")) {
            state.add(USK_TEXT("Battery"), values["level"] + " %");
        }
        if (const double tenths = values["temperature"].toDouble(); tenths > 0) {
            state.add(USK_TEXT("Battery temperature"), QString::number(tenths / 10, 'f', 1) + " °C");
        }
    }
    if (const auto disk = shell(serial, {"df", "-k", "/data"})) {
        const auto fields = disk->text().trimmed().section(u'\n', -1).simplified().split(u' ');
        if (fields.size() >= 4) {
            state.add(USK_TEXT("Storage"), QString("%1 / %2").arg(formatSize(fields[2].toULongLong() * KiB),
                                                                  formatSize(fields[1].toULongLong() * KiB)));
        }
    }
    if (const auto screen = shell(serial, {"wm", "size"})) {
        state.add(USK_TEXT("Screen"), screen->text().section(u':', -1));
    }
    return DeviceReport{system, state};
}

Result<QByteArray> AndroidBridge::screenshot(const QString& serial) const
{
    if (!isSafeIdentifier(serial)) {
        return unknownDevice();
    }
    const auto output =
        m_runner.runChecked({"adb", {"-s", serial, "exec-out", "screencap", "-p"}, {}, std::chrono::seconds(30)});
    if (!output) {
        return std::unexpected(output.error());
    }
    if (!output->standardOutput.startsWith("\x89PNG")) {
        return fail(ErrorCode::Format, USK_TEXT("The telephone did not send an image."));
    }
    return output->standardOutput;
}

Status AndroidBridge::install(const QString& serial, const QString& package) const
{
    if (!isSafeIdentifier(serial)) {
        return unknownDevice();
    }
    USK_TRY(m_runner.runChecked({"adb", {"-s", serial, "install", "-r", package}, {}, std::chrono::minutes(10)}));
    return {};
}

QMap<QString, QString> AppleBridge::parseInfo(const QString& text)
{
    QMap<QString, QString> values;
    for (const auto& line : text.split(u'\n')) {
        const auto position = line.indexOf(u':');
        if (position > 0) {
            values[line.left(position).trimmed()] = line.mid(position + 1).trimmed();
        }
    }
    return values;
}

Result<QStringList> AppleBridge::devices() const
{
    const auto output = m_runner.runChecked({"idevice_id", {"--list"}});
    return output ? Result<QStringList>(output->text().split(u'\n', Qt::SkipEmptyParts))
                  : std::unexpected(output.error());
}

Result<DeviceReport> AppleBridge::describe(const QString& identifier) const
{
    if (!isSafeIdentifier(identifier)) {
        return unknownDevice();
    }
    const auto output = m_runner.runChecked({"ideviceinfo", {"--udid", identifier}});
    if (!output) {
        return fail(ErrorCode::Denied, USK_TEXT("Unlock the device, then choose to trust this computer."),
                    output.error().details);
    }
    const auto values = parseInfo(output->text());
    ReportSection system{USK_TEXT("Apple")};
    system.add(USK_TEXT("Name"), values["DeviceName"]);
    system.add(USK_TEXT("Model"), values["ProductType"]);
    system.add(USK_TEXT("Version"), values["ProductVersion"]);
    system.add(USK_TEXT("Build"), values["BuildVersion"]);
    system.add(USK_TEXT("Processor"), values["CPUArchitecture"]);
    system.add(USK_TEXT("Activation"), values["ActivationState"]);

    ReportSection state{USK_TEXT("State")};
    const auto domain = [&](const char* name) {
        const auto result = m_runner.runChecked({"ideviceinfo", {"--udid", identifier, "--domain", name}});
        return result ? parseInfo(result->text()) : QMap<QString, QString>();
    };
    if (const auto battery = domain("com.apple.mobile.battery"); battery.contains("BatteryCurrentCapacity")) {
        state.add(USK_TEXT("Battery"), battery["BatteryCurrentCapacity"] + " %");
    }
    if (const auto disk = domain("com.apple.disk_usage"); disk.contains("TotalDataCapacity")) {
        const auto total = disk["TotalDataCapacity"].toULongLong();
        const auto available = disk["TotalDataAvailable"].toULongLong();
        state.add(USK_TEXT("Storage"),
                  QString("%1 / %2").arg(formatSize(total - std::min(total, available)), formatSize(total)));
    }
    return DeviceReport{system, state};
}

Status AppleBridge::pair(const QString& identifier) const
{
    if (!isSafeIdentifier(identifier)) {
        return unknownDevice();
    }
    const auto output = m_runner.runChecked({"idevicepair", {"--udid", identifier, "pair"}});
    if (!output) {
        return fail(ErrorCode::Denied, USK_TEXT("Unlock the device, then choose to trust this computer."),
                    output.error().details);
    }
    return {};
}

} // namespace usk

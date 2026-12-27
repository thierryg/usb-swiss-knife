#include "core/devices/PrintScan.h"

#include <QRegularExpression>

#include <algorithm>

namespace usk {

QList<PrinterQueue> PrinterManager::parseQueues(const QString& devices, const QString& states,
                                                const QString& defaultQueue)
{
    QList<PrinterQueue> queues;
    // "device for Office: usb://HP/LaserJet?serial=1"
    static const QRegularExpression device(R"(^device for (\S+): (\S+))", QRegularExpression::MultilineOption);
    auto matches = device.globalMatch(devices);
    while (matches.hasNext()) {
        const auto match = matches.next();
        PrinterQueue queue{match.captured(1), match.captured(2)};
        // "printer Office is idle.  enabled since ..." or "printer Office disabled since ..."
        const QRegularExpression state(
            QString(R"(^printer %1 (?:is |now )?(\w+))").arg(QRegularExpression::escape(queue.name)),
            QRegularExpression::MultilineOption);
        queue.state = state.match(states).captured(1);
        queue.isDefault = defaultQueue.section(u':', 1).trimmed() == queue.name;
        queues << queue;
    }
    return queues;
}

Result<QList<PrinterQueue>> PrinterManager::queues() const
{
    const auto devices = m_runner.run({"lpstat", {"-v"}});
    if (!devices) {
        return std::unexpected(devices.error());
    }
    const auto states = m_runner.run({"lpstat", {"-p"}});
    const auto defaultQueue = m_runner.run({"lpstat", {"-d"}});
    return parseQueues(devices->text(), states ? states->text() : QString(),
                       defaultQueue ? defaultQueue->text() : QString());
}

Result<QString> PrinterManager::print(const QString& queue, const QString& file) const
{
    const auto output = m_runner.runChecked({"lp", {"-d", queue, "--", file}});
    if (!output) {
        return std::unexpected(output.error());
    }
    return output->text().section("request id is ", 1).section(u' ', 0, 0);
}

Status PrinterManager::cancelAll(const QString& queue) const
{
    USK_TRY(m_runner.runChecked({"cancel", {"-a", queue}}));
    return {};
}

QList<ScannerDevice> ScannerManager::parseDevices(const QString& text)
{
    QList<ScannerDevice> devices;
    for (const auto& line : text.split(u'\n', Qt::SkipEmptyParts)) {
        const auto fields = line.split(u'\t');
        // A webcam is also a scanner for SANE.
        if (fields.size() >= 2 && !fields[0].startsWith("v4l:")) {
            devices << ScannerDevice{fields[0], fields[1].simplified()};
        }
    }
    return devices;
}

Result<QList<ScannerDevice>> ScannerManager::devices() const
{
    const auto output =
        m_runner.runChecked({"scanimage", {"--formatted-device-list=%d%t%v %m%n"}, {}, std::chrono::seconds(60)});
    return output ? Result<QList<ScannerDevice>>(parseDevices(output->text())) : std::unexpected(output.error());
}

ScannerOptions ScannerManager::parseOptions(const QString& text)
{
    ScannerOptions options;
    // "    --mode Lineart|Gray|Color [Gray]"
    const auto values = [&text](const char* name) {
        const QRegularExpression pattern(QString(R"(^\s*%1[ =](.+?)(?:\s\[[^\]]*\])*\s*$)").arg(name),
                                         QRegularExpression::MultilineOption);
        return pattern.match(text).captured(1).trimmed();
    };
    options.modes = values("--mode").split(u'|', Qt::SkipEmptyParts);
    options.sources = values("--source").split(u'|', Qt::SkipEmptyParts);
    auto resolution = values("--resolution").remove("dpi");
    static const QRegularExpression interval(R"(^(\d+)\.\.(\d+))");
    if (const auto match = interval.match(resolution); match.hasMatch()) {
        const int minimum = match.captured(1).toInt();
        const int maximum = match.captured(2).toInt();
        for (const int value : {75, 100, 150, 200, 300, 600, 1200, 2400}) {
            if (value >= minimum && value <= maximum) {
                options.resolutions << value;
            }
        }
    } else {
        for (const auto& item : resolution.split(u'|', Qt::SkipEmptyParts)) {
            if (const int value = item.trimmed().toInt(); value > 0) {
                options.resolutions << value;
            }
        }
    }
    return options;
}

Result<ScannerOptions> ScannerManager::options(const QString& device) const
{
    const auto output =
        m_runner.runChecked({"scanimage", {"--device-name=" + device, "--all-options"}, {}, std::chrono::seconds(30)});
    return output ? Result<ScannerOptions>(parseOptions(output->text())) : std::unexpected(output.error());
}

Result<QByteArray> ScannerManager::scan(const QString& device, const QString& mode, int resolution,
                                        const QString& source) const
{
    QStringList arguments{"--device-name=" + device, "--format=png"};
    if (!mode.isEmpty()) {
        arguments << "--mode=" + mode;
    }
    if (resolution > 0) {
        arguments << "--resolution=" + QString::number(resolution);
    }
    if (!source.isEmpty()) {
        arguments << "--source=" + source;
    }
    const auto output = m_runner.runChecked({"scanimage", arguments, {}, std::chrono::minutes(10)});
    if (!output) {
        return std::unexpected(output.error());
    }
    if (output->standardOutput.isEmpty()) {
        return fail(ErrorCode::Io, USK_TEXT("The scanner did not send an image."), output->errorText());
    }
    return output->standardOutput;
}

} // namespace usk

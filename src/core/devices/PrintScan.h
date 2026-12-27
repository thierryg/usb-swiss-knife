/// @file PrintScan.h
/// Printers (CUPS) and scanners (SANE).
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/common/Result.h"

#include <QList>

namespace usk {

struct PrinterQueue
{
    QString name;
    QString uri{};
    QString state{};
    bool isDefault{false};

    [[nodiscard]] bool isUsb() const
    {
        return uri.startsWith("usb:") || uri.startsWith("hp:/usb") || uri.contains("127.0.0.1") ||
               uri.contains("localhost"); // ipp-usb publishes the printer on the local host.
    }
};

/// Adapter of the CUPS programs.
class PrinterManager
{
public:
    explicit PrinterManager(const IProcessRunner& runner) : m_runner(runner) {}

    [[nodiscard]] Result<QList<PrinterQueue>> queues() const;
    /// Prints a file. Returns the identifier of the job.
    [[nodiscard]] Result<QString> print(const QString& queue, const QString& file) const;
    [[nodiscard]] Status cancelAll(const QString& queue) const;

    [[nodiscard]] static QList<PrinterQueue> parseQueues(const QString& devices, const QString& states,
                                                         const QString& defaultQueue);

private:
    const IProcessRunner& m_runner;
};

struct ScannerDevice
{
    QString name; ///< Name for SANE, such as "epson2:libusb:001:004".
    QString label{};
};

struct ScannerOptions
{
    QStringList modes{};      ///< "Color", "Gray", "Lineart"
    QList<int> resolutions{}; ///< In dots per inch.
    QStringList sources{};    ///< "Flatbed", "ADF"
};

/// Adapter of the program scanimage.
class ScannerManager
{
public:
    explicit ScannerManager(const IProcessRunner& runner) : m_runner(runner) {}

    /// Searches the scanners. SANE needs several seconds.
    [[nodiscard]] Result<QList<ScannerDevice>> devices() const;
    [[nodiscard]] Result<ScannerOptions> options(const QString& device) const;
    /// Returns a PNG image.
    [[nodiscard]] Result<QByteArray> scan(const QString& device, const QString& mode, int resolution,
                                          const QString& source) const;

    [[nodiscard]] static QList<ScannerDevice> parseDevices(const QString& text);
    [[nodiscard]] static ScannerOptions parseOptions(const QString& text);

private:
    const IProcessRunner& m_runner;
};

} // namespace usk

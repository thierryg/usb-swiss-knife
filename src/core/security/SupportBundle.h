/// @file SupportBundle.h
/// Technical report about the USB system.
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/storage/BlockTypes.h"
#include "core/usb/UsbDiagnostics.h"
#include "core/usb/UsbTypes.h"

#include <QJsonObject>
#include <QMap>

namespace usk {

/// Replaces the private data with stable aliases: the same value always has the same alias, so
/// the report stays useful.
class Anonymizer
{
public:
    void addSecret(const QString& value, const QString& category);
    /// Replaces the registered values, the MAC addresses, the user name and the host name.
    [[nodiscard]] QString apply(QString text);

private:
    QString aliasFor(const QString& value, const QString& category);

    QMap<QString, QString> m_aliases;
    QMap<QString, int> m_counters;
};

/// A program that a function of the application needs.
struct Dependency
{
    QString program;
    Message purpose;
    QString path{}; ///< Empty when it is not installed.
};
[[nodiscard]] QList<Dependency> checkDependencies(const IProcessRunner& runner);

/// Data of a report.
struct SupportData
{
    QList<UsbDevice> devices{};
    QList<Drive> drives{};
    QList<Finding> findings{};
    QList<Dependency> dependencies{};
    QString kernelLog{};
};

[[nodiscard]] QJsonObject toJson(const UsbDevice& device);
[[nodiscard]] QJsonObject toJson(const Drive& drive);
[[nodiscard]] QJsonObject toJson(const Finding& finding);

/// Messages of the kernel about USB and storage.
[[nodiscard]] QString readKernelLog(const IProcessRunner& runner);

/// Creates the report in JSON. The private data is replaced when `anonymous` is true.
[[nodiscard]] QByteArray createSupportBundle(const SupportData& data, bool anonymous);

} // namespace usk

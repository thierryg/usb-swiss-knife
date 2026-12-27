/// @file DriverResolver.h
/// Finds the kernel modules that support an interface.
#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <mutex>

namespace usk {

/// Matches the modalias of an interface with the tables of the installed kernel
/// (/lib/modules/VERSION/modules.alias and modules.builtin.modinfo). This is what modprobe does,
/// so the answer is right even when no driver is bound.
class DriverResolver
{
public:
    /// Uses the tables of the running kernel.
    DriverResolver();
    explicit DriverResolver(QString modulesDirectory);

    [[nodiscard]] QStringList modulesFor(const QString& modalias) const;

private:
    struct Alias
    {
        QByteArray pattern;
        QString module;
    };
    void load() const;

    QString m_directory;
    mutable std::once_flag m_once;
    mutable std::mutex m_mutex;
    mutable QList<Alias> m_aliases; ///< Aliases that start with "usb:" only.
    mutable QHash<QString, QStringList> m_cache;
};

} // namespace usk

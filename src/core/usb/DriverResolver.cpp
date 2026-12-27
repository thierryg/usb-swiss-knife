#include "core/usb/DriverResolver.h"

#include <QFile>
#include <QSysInfo>

#include <fnmatch.h>

namespace usk {

DriverResolver::DriverResolver() : DriverResolver("/lib/modules/" + QSysInfo::kernelVersion()) {}

DriverResolver::DriverResolver(QString modulesDirectory) : m_directory(std::move(modulesDirectory)) {}

void DriverResolver::load() const
{
    if (QFile file(m_directory + "/modules.alias"); file.open(QIODevice::ReadOnly)) {
        while (!file.atEnd()) {
            const auto line = file.readLine().trimmed(); // alias PATTERN MODULE
            if (!line.startsWith("alias usb:")) {
                continue;
            }
            const auto space = line.lastIndexOf(' ');
            m_aliases << Alias{line.mid(6, space - 6), QString::fromLatin1(line.mid(space + 1))};
        }
    }
    // Drivers compiled into the kernel: records "module.alias=PATTERN" that end with a zero.
    if (QFile file(m_directory + "/modules.builtin.modinfo"); file.open(QIODevice::ReadOnly)) {
        for (const auto& record : file.readAll().split('\0')) {
            const auto position = record.indexOf(".alias=usb:");
            if (position > 0) {
                m_aliases << Alias{record.mid(position + 7), QString::fromLatin1(record.left(position))};
            }
        }
    }
}

QStringList DriverResolver::modulesFor(const QString& modalias) const
{
    if (modalias.isEmpty()) {
        return {};
    }
    std::call_once(m_once, [this] { load(); });
    const std::lock_guard lock(m_mutex);
    if (const auto cached = m_cache.constFind(modalias); cached != m_cache.cend()) {
        return *cached;
    }
    QStringList modules;
    const auto subject = modalias.toLatin1();
    for (const auto& alias : std::as_const(m_aliases)) {
        if (!modules.contains(alias.module) && ::fnmatch(alias.pattern.constData(), subject.constData(), 0) == 0) {
            modules << alias.module;
        }
    }
    m_cache.insert(modalias, modules);
    return modules;
}

} // namespace usk

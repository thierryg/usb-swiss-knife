#include "core/storage/IsoExtractor.h"

#include "core/common/Units.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>

#include <algorithm>

namespace usk {
namespace {

constexpr quint64 FAT_LIMIT = 4 * GiB - 1;
constexpr quint64 CLUSTER = 16 * KiB; ///< A file always uses complete clusters.

/// Windows Setup accepts its image in several parts.
bool isWindowsImage(const QString& relative)
{
    return relative.compare("sources/install.wim", Qt::CaseInsensitive) == 0;
}

} // namespace

IsoExtractor::IsoExtractor(const IProcessRunner& runner, BootConfigPatcher patcher,
                           std::function<void(const Message&)> log)
    : m_runner(runner), m_patcher(std::move(patcher)), m_log(std::move(log))
{
}

Result<QList<IsoExtractor::Item>> IsoExtractor::collect(const QString& source, quint64 available) const
{
    const auto root = QFileInfo(source).canonicalFilePath() + '/';
    QList<Item> items;
    quint64 total = 0;
    QDirIterator iterator(source, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
        const QString path = iterator.next();
        const QFileInfo info(path);
        // FAT has no symbolic links: the target is copied, only when it is inside of the image.
        const auto real = info.canonicalFilePath();
        if (!real.startsWith(root) || !QFileInfo(real).isFile()) {
            continue;
        }
        const Item item{real, path.mid(source.size() + 1), static_cast<quint64>(QFileInfo(real).size())};
        if (item.size > FAT_LIMIT) {
            if (!isWindowsImage(item.relative)) {
                return fail(ErrorCode::InvalidArgument,
                            {USK_TEXT("The file %1 is larger than 4 GB, the limit of FAT32. Write "
                                      "the image byte by byte instead."),
                             {item.relative}});
            }
            if (m_runner.findExecutable("wimlib-imagex").isEmpty()) {
                return fail(ErrorCode::NotFound, {USK_TEXT("The program %1 is not installed."), {"wimlib-imagex"}});
            }
        }
        total += (item.size + CLUSTER - 1) / CLUSTER * CLUSTER;
        items << item;
    }
    if (items.isEmpty()) {
        return fail(ErrorCode::Format, USK_TEXT("The image contains no file."));
    }
    if (total > available) {
        return fail(ErrorCode::InvalidArgument, {USK_TEXT("The files need %1, and the partition has %2."),
                                                 {formatSize(total), formatSize(available)}});
    }
    return items;
}

Status IsoExtractor::check(const QString& source, quint64 capacity) const
{
    // The allocation tables of FAT32 need less than 1 % of the partition.
    const auto items = collect(source, capacity - capacity / 100);
    return items ? Status{} : std::unexpected(items.error());
}

Status IsoExtractor::copyFile(const Item& item, const QString& target,
                              const std::function<Status(quint64)>& advance) const
{
    QFile input(item.source);
    QFile output(target);
    if (!input.open(QIODevice::ReadOnly)) {
        return fail(ErrorCode::Io, {USK_TEXT("Cannot open the file %1."), {item.relative}}, input.errorString());
    }
    if (!output.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return fail(ErrorCode::Io, {USK_TEXT("Cannot create the file %1."), {item.relative}}, output.errorString());
    }
    if (BootConfigPatcher::isBootConfig(item.relative) && item.size <= MiB) {
        const auto text = m_patcher.patch(input.readAll());
        if (output.write(text) != text.size() || !output.flush()) {
            return fail(ErrorCode::Io, {USK_TEXT("Cannot create the file %1."), {item.relative}}, output.errorString());
        }
        return advance(item.size);
    }
    QByteArray buffer(static_cast<int>(4 * MiB), Qt::Uninitialized);
    for (;;) {
        const auto count = input.read(buffer.data(), buffer.size());
        if (count < 0) {
            return fail(ErrorCode::Io, USK_TEXT("The image cannot be read."), input.errorString());
        }
        if (count == 0) {
            break;
        }
        if (output.write(buffer.constData(), count) != count) {
            return fail(ErrorCode::Io, {USK_TEXT("Cannot create the file %1."), {item.relative}}, output.errorString());
        }
        USK_TRY(advance(static_cast<quint64>(count)));
    }
    if (!output.flush()) {
        return fail(ErrorCode::Io, {USK_TEXT("Cannot create the file %1."), {item.relative}}, output.errorString());
    }
    return {};
}

Status IsoExtractor::copy(const QString& source, const QString& destination, const IoMonitor& monitor) const
{
    const auto items = collect(source, static_cast<quint64>(QStorageInfo(destination).bytesAvailable()));
    if (!items) {
        return std::unexpected(items.error());
    }
    quint64 total = 0;
    for (const auto& item : *items) {
        total += item.size;
    }
    quint64 done = 0;
    QElapsedTimer clock;
    clock.start();
    const auto advance = [&](quint64 bytes) -> Status {
        done += bytes;
        if (monitor.cancelled && monitor.cancelled()) {
            return fail(ErrorCode::Cancelled, USK_TEXT("The operation was cancelled."));
        }
        if (monitor.progress && total > 0) {
            const auto seconds = std::max(0.001, static_cast<double>(clock.elapsed()) / 1000);
            monitor.progress(static_cast<double>(done) / static_cast<double>(total),
                             static_cast<double>(done) / seconds);
        }
        return {};
    };
    for (const auto& item : *items) {
        const QString target = destination + '/' + item.relative;
        if (!QDir().mkpath(QFileInfo(target).path())) {
            return fail(ErrorCode::Io,
                        {USK_TEXT("Cannot create the directory %1."), {QFileInfo(item.relative).path()}});
        }
        if (item.size > FAT_LIMIT) {
            const auto parts = QFileInfo(target).path() + "/install.swm";
            const auto split = m_runner.runChecked({"wimlib-imagex",
                                                    {"split", item.source, parts, "3800"},
                                                    {},
                                                    std::chrono::milliseconds::zero(),
                                                    monitor.cancelled});
            USK_TRY(split);
            USK_TRY(advance(item.size));
        } else {
            USK_TRY(copyFile(item, target, advance));
        }
    }

    const QDir efi(destination + "/EFI/BOOT");
    if (efi.entryList({"boot*.efi"}, QDir::Files).isEmpty()) { // Not case-sensitive.
        m_log(USK_TEXT("The image has no boot program for UEFI. The drive may not start."));
    }
    return {};
}

Status IsoExtractor::installLegacyBoot(const QString& disk, const QString& mountPoint, const IoMonitor& monitor) const
{
    QString program = m_runner.findExecutable("grub-install");
    QString directory = "grub";
    if (program.isEmpty()) {
        program = m_runner.findExecutable("grub2-install");
        directory = "grub2";
    }
    if (program.isEmpty()) {
        m_log(USK_TEXT("GRUB for BIOS is not installed: the drive only starts with UEFI."));
        return {};
    }
    const QString boot = mountPoint + "/boot";
    const QString menu = boot + '/' + directory + "/grub.cfg";
    if (!QFileInfo::exists(menu)) {
        QString existing;
        for (const char* candidate :
             {"/boot/grub/grub.cfg", "/boot/grub2/grub.cfg", "/EFI/BOOT/grub.cfg", "/EFI/boot/grub.cfg"}) {
            if (QFileInfo::exists(mountPoint + candidate)) {
                existing = candidate;
                break;
            }
        }
        if (existing.isEmpty()) {
            m_log(USK_TEXT("The image has no menu for GRUB: the drive only starts with UEFI."));
            return {};
        }
        QDir().mkpath(boot + '/' + directory);
        QFile file(menu);
        if (!file.open(QIODevice::WriteOnly) || file.write("configfile " + existing.toUtf8() + '\n') < 0) {
            return fail(ErrorCode::Io, {USK_TEXT("Cannot create the file %1."), {menu}});
        }
    }
    const auto output =
        m_runner.runChecked({program,
                             {"--target=i386-pc", "--boot-directory=" + boot, "--recheck", "--no-floppy", disk},
                             {},
                             std::chrono::minutes(5),
                             monitor.cancelled});
    if (!output) {
        if (output.error().code == ErrorCode::Cancelled) {
            return std::unexpected(output.error());
        }
        m_log(USK_TEXT("GRUB for BIOS could not be installed: the drive only starts with UEFI."));
        m_log(Message(output.error().english()));
    }
    return {};
}

} // namespace usk

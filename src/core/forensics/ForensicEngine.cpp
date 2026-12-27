#include "core/forensics/ForensicEngine.h"

#include "core/common/Units.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>

#include <algorithm>
#include <array>
#include <cmath>

namespace usk {
namespace {

constexpr quint64 SECTOR = 512;
constexpr qint64 CHUNK = 4 * static_cast<qint64>(MiB);

Status report(const IoMonitor& monitor, quint64 done, quint64 total)
{
    if (monitor.cancelled && monitor.cancelled()) {
        return fail(ErrorCode::Cancelled, USK_TEXT("The operation was cancelled."));
    }
    if (monitor.progress && total > 0) {
        monitor.progress(std::min(1.0, static_cast<double>(done) / static_cast<double>(total)), 0);
    }
    return {};
}

QString fixedText(const QByteArray& bytes)
{
    return QString::fromLatin1(bytes.constData(),
                               static_cast<int>(qstrnlen(bytes.constData(), static_cast<size_t>(bytes.size()))))
        .trimmed();
}

/// Recognizes a file system from its header. Several fields are compared, because the signature
/// alone also appears in ordinary data.
std::optional<FoundVolume> identifyVolume(const IByteSource& s, quint64 offset)
{
    const auto header = s.read(offset, 2048);
    if (header.size() < 2048) {
        return std::nullopt;
    }
    FoundVolume volume{offset};
    if (header.mid(3, 8) == "NTFS    ") {
        volume.filesystem = "ntfs";
        volume.size = s.u64le(offset + 40) * s.u16le(offset + 11);
    } else if (header.mid(3, 8) == "EXFAT   ") {
        volume.filesystem = "exfat";
        volume.size = s.u64le(offset + 72) << std::min<int>(s.u8(offset + 108), 12);
    } else if (header.mid(82, 5) == "FAT32" && s.u16le(offset + 510) == 0xaa55) {
        volume.filesystem = "vfat";
        volume.size = static_cast<quint64>(s.u32le(offset + 32)) * s.u16le(offset + 11);
        volume.label = fixedText(header.mid(71, 11));
    } else if (header.mid(54, 3) == "FAT" && s.u16le(offset + 510) == 0xaa55) {
        const quint64 small = s.u16le(offset + 19);
        volume.filesystem = "vfat";
        volume.size = (small != 0 ? small : s.u32le(offset + 32)) * s.u16le(offset + 11);
        volume.label = fixedText(header.mid(43, 11));
    } else if (s.u16le(offset + 1080) == 0xef53 && s.u32le(offset + 1024 + 24) <= 6 &&
               s.u16le(offset + 1024 + 90) == 0) { // Superblock of the group 0, not a copy.
        volume.filesystem = "ext4";
        volume.size = static_cast<quint64>(s.u32le(offset + 1028)) * (1024ULL << s.u32le(offset + 1048));
        volume.label = fixedText(header.mid(1144, 16));
    } else if (header.startsWith(QByteArray("LUKS\xba\xbe", 6))) {
        volume.filesystem = "crypto_LUKS";
    } else if (header.mid(3, 8) == "-FVE-FS-") {
        volume.filesystem = "BitLocker";
    } else if (header.startsWith("XFSB")) {
        volume.filesystem = "xfs";
        volume.size = s.u64be(offset + 8) * s.u32be(offset + 4);
        volume.label = fixedText(header.mid(108, 12));
    } else if (s.matches(offset + 65536 + 64, "_BHRfS_M")) {
        volume.filesystem = "btrfs";
        volume.size = s.u64le(offset + 65536 + 112);
        volume.label = fixedText(s.read(offset + 65536 + 299, 256));
    } else {
        return std::nullopt;
    }
    return volume;
}

QList<FoundVolume> readPartitionTable(const IByteSource& s)
{
    QList<FoundVolume> volumes;
    const auto add = [&](quint64 start, quint64 sectors) {
        if (start == 0 || sectors == 0 || start * SECTOR >= s.size()) {
            return;
        }
        auto volume = identifyVolume(s, start * SECTOR).value_or(FoundVolume{start * SECTOR});
        volume.size = sectors * SECTOR;
        volumes << volume;
    };
    if (s.matches(SECTOR, "EFI PART")) {
        const quint64 entries = s.u64le(SECTOR + 72) * SECTOR;
        const quint64 size = s.u32le(SECTOR + 84);
        for (quint32 i = 0; i < std::min<quint32>(s.u32le(SECTOR + 80), 256) && size >= 128; ++i) {
            const auto entry = entries + i * size;
            const auto first = s.u64le(entry + 32);
            const auto last = s.u64le(entry + 40);
            add(first, last >= first ? last - first + 1 : 0);
        }
    } else if (s.u16le(510) == 0xaa55 && !identifyVolume(s, 0)) {
        for (quint64 i = 0; i < 4; ++i) {
            add(s.u32le(446 + i * 16 + 8), s.u32le(446 + i * 16 + 12));
        }
    }
    return volumes;
}

Status writeCarved(const IByteSource& source, CarvedFile& file, const QString& directory, QSet<QString>& hashes)
{
    const QString folder = directory + '/' + file.extension;
    const QString name =
        QString("%1/%2.%3").arg(folder).arg(file.offset / SECTOR, 10, 10, QChar('0')).arg(file.extension);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QDir().mkpath(folder);
    QSaveFile output(name);
    if (!output.open(QIODevice::WriteOnly)) {
        return fail(ErrorCode::Io, {USK_TEXT("Cannot create the file %1."), {name}}, output.errorString());
    }
    for (quint64 done = 0; done < file.size;) {
        const auto data =
            source.read(file.offset + done, static_cast<qint64>(std::min<quint64>(CHUNK, file.size - done)));
        if (data.isEmpty()) {
            break;
        }
        hash.addData(data);
        if (output.write(data) != data.size()) {
            return fail(ErrorCode::Io, {USK_TEXT("Cannot create the file %1."), {name}}, output.errorString());
        }
        done += static_cast<quint64>(data.size());
    }
    file.sha256 = QString::fromLatin1(hash.result().toHex());
    if (hashes.contains(file.sha256)) {
        file.duplicate = true; // The temporary file is deleted.
        return {};
    }
    hashes << file.sha256;
    if (!output.commit()) {
        return fail(ErrorCode::Io, {USK_TEXT("Cannot create the file %1."), {name}}, output.errorString());
    }
    file.path = name;
    return {};
}

/// Number of blocks of each kind, and the entropy of a block.
double entropyOf(const char* data, qsizetype size)
{
    std::array<int, 256> counts{};
    for (qsizetype i = 0; i < size; ++i) {
        ++counts[static_cast<quint8>(data[i])];
    }
    double entropy = 0;
    for (const int count : counts) {
        if (count > 0) {
            const double probability = static_cast<double>(count) / static_cast<double>(size);
            entropy -= probability * std::log2(probability);
        }
    }
    return entropy;
}

} // namespace

QList<FoundVolume> findVolumes(const IByteSource& source)
{
    auto volumes = readPartitionTable(source);
    const auto isKnown = [&volumes](quint64 offset) {
        return std::ranges::any_of(volumes, [offset](const FoundVolume& volume) {
            return volume.offset == offset ||
                   // The content of a healthy volume is not searched: it can contain disk images.
                   (!volume.filesystem.isEmpty() && offset > volume.offset && offset < volume.offset + volume.size);
        });
    };
    const auto search = [&](quint64 offset) {
        if (isKnown(offset)) {
            return;
        }
        if (auto volume = identifyVolume(source, offset)) {
            volume->size = std::min(volume->size, source.size() - offset);
            volume->lost = offset != 0; // A drive without a table starts with its file system.
            volumes << *volume;
        }
    };
    search(0);
    search(63 * SECTOR); // Partitions of the time of Windows XP.
    for (quint64 offset = MiB; offset < source.size(); offset += MiB) {
        search(offset);
    }
    std::ranges::sort(volumes, {}, &FoundVolume::offset);
    return volumes;
}

Result<QList<CarvedFile>> carveFiles(const IByteSource& source, const CarveOptions& options, const IoMonitor& monitor,
                                     const std::function<void(const CarvedFile&)>& found)
{
    const auto& parsers = FormatRegistry::instance().parsers();
    const auto alignment = static_cast<quint64>(std::max(1, options.alignment));
    // Index by first byte of the signature, so most sectors need a single comparison.
    std::array<QList<int>, 256> index;
    QSet<int> offsets;
    for (size_t i = 0; i < parsers.size(); ++i) {
        index[static_cast<quint8>(parsers[i]->magic().at(0))] << static_cast<int>(i);
        offsets << parsers[i]->magicOffset();
    }

    QList<CarvedFile> files;
    QSet<QString> hashes;
    quint64 position = 0;
    while (position < source.size() && files.size() < options.maximumFiles) {
        const auto block = source.read(position, CHUNK + 64);
        if (block.isEmpty()) {
            break;
        }
        const auto scanned = std::min<quint64>(CHUNK, static_cast<quint64>(block.size()));
        quint64 next = position + (scanned + alignment - 1) / alignment * alignment;
        for (quint64 local = 0; local < scanned; local += alignment) {
            std::optional<ParsedFile> parsed;
            for (const int magicOffset : std::as_const(offsets)) {
                const auto start = static_cast<qsizetype>(local) + magicOffset;
                if (parsed || start >= block.size()) {
                    continue;
                }
                for (const int candidate : std::as_const(index[static_cast<quint8>(block[start])])) {
                    const auto& parser = *parsers[static_cast<size_t>(candidate)];
                    const auto magic = parser.magic();
                    if (parser.magicOffset() == magicOffset &&
                        QByteArray::fromRawData(
                            block.constData() + start,
                            static_cast<int>(std::min<qsizetype>(magic.size(), block.size() - start))) == magic) {
                        const auto limit = std::min(source.size(), position + local + options.maximumFileSize);
                        parsed = parser.parse(source, position + local, limit);
                        if (parsed) {
                            break;
                        }
                    }
                }
            }
            if (!parsed || parsed->size == 0) {
                continue;
            }
            if (!options.extensions.isEmpty() && !options.extensions.contains(parsed->extension)) {
                continue;
            }
            CarvedFile file{position + local, parsed->size, parsed->format, parsed->extension, parsed->complete};
            if (!options.outputDirectory.isEmpty()) {
                USK_TRY(writeCarved(source, file, options.outputDirectory, hashes));
            }
            files << file;
            if (found) {
                found(file);
            }
            if (file.complete) { // Its content, such as a thumbnail, is not another file.
                next = position + (local + file.size + alignment - 1) / alignment * alignment;
                break;
            }
        }
        position = next;
        USK_TRY(report(monitor, position, source.size()));
    }
    return files;
}

QList<DeletedFile> DeletedFileFinder::parse(const QString& text, quint64 volumeOffset)
{
    // "r/r * 12-128-1(realloc):\tDocuments/report.pdf"
    static const QRegularExpression pattern(R"(^(\S)/(\S) \* ([\d-]+)(\(realloc\))?:\t(.+)$)",
                                            QRegularExpression::MultilineOption);
    QList<DeletedFile> files;
    auto matches = pattern.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        DeletedFile file;
        file.isDirectory = match.captured(1) == "d" || match.captured(2) == "d";
        file.inode = match.captured(3);
        file.reallocated = !match.captured(4).isEmpty();
        file.path = match.captured(5).trimmed();
        file.volumeOffset = volumeOffset;
        files << file;
    }
    return files;
}

Result<QList<DeletedFile>> DeletedFileFinder::list(const QString& image, const FoundVolume& volume) const
{
    const auto output = m_runner.runChecked(
        {"fls", {"-r", "-d", "-p", "-o", QString::number(volume.offset / SECTOR), image}, {}, std::chrono::hours(1)});
    return output ? Result<QList<DeletedFile>>(parse(output->text(), volume.offset)) : std::unexpected(output.error());
}

Result<QString> DeletedFileFinder::recover(const QString& image, const DeletedFile& file,
                                           const QString& directory) const
{
    const auto output =
        m_runner.runChecked({"icat",
                             {"-r", "-o", QString::number(file.volumeOffset / SECTOR), image, file.inode},
                             {},
                             std::chrono::hours(1)});
    if (!output) {
        return std::unexpected(output.error());
    }
    // The name comes from the evidence: it must not lead outside of the directory.
    QStringList parts;
    for (auto part : file.path.split(u'/', Qt::SkipEmptyParts)) {
        part.remove(QRegularExpression(R"([\x00-\x1f])"));
        parts << (part == ".." || part == "." || part.isEmpty() ? QString("_") : part.left(200));
    }
    const QString base = directory + '/' + parts.join(u'/');
    QString path = base;
    for (int i = 1; QFileInfo::exists(path); ++i) {
        path = base + QString(".%1").arg(i);
    }
    USK_TRY(writePrivateFile(path, output->standardOutput));
    return path;
}

const QMap<QString, QString>& searchPresets()
{
    static const QMap<QString, QString> presets{
        {"email", R"([A-Za-z0-9._%+-]{1,64}@[A-Za-z0-9.-]{1,190}\.[A-Za-z]{2,12})"},
        {"url", R"((?:https?|ftp)://[A-Za-z0-9._~:/?#@!$&'()*+,;=%-]{4,300})"},
        {"ipv4", R"(\b(?:(?:25[0-5]|2[0-4]\d|1?\d?\d)\.){3}(?:25[0-5]|2[0-4]\d|1?\d?\d)\b)"},
        {"iban", R"(\b[A-Z]{2}\d{2}(?: ?[A-Z0-9]{4}){3,7}(?: ?[A-Z0-9]{1,3})?\b)"},
        {"mac", R"(\b(?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}\b)"}};
    return presets;
}

namespace {

/// Binary data is rarely valid UTF-16, and the regular expressions refuse the whole block when
/// it is not. The length does not change, so the positions stay valid.
void replaceLoneSurrogates(QString& text)
{
    auto* data = text.data();
    const auto size = text.size();
    for (qsizetype i = 0; i < size; ++i) {
        if (!data[i].isSurrogate()) {
            continue;
        }
        if (data[i].isHighSurrogate() && i + 1 < size && data[i + 1].isLowSurrogate()) {
            ++i;
        } else {
            data[i] = QChar::ReplacementCharacter;
        }
    }
}

} // namespace

Result<QList<TextMatch>> searchText(const IByteSource& source, const SearchOptions& options, const IoMonitor& monitor)
{
    constexpr quint64 OVERLAP = 1024;
    const auto flags =
        options.caseSensitive ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption;
    // Latin-1 keeps one character for each byte, so a position in the text is an offset. The
    // text to find is converted to its bytes in UTF-8 in the same way.
    const auto toBytes = [](const QString& text) { return QString::fromLatin1(text.toUtf8()); };
    const QRegularExpression narrow(
        options.regularExpression ? options.pattern : QRegularExpression::escape(toBytes(options.pattern)), flags);
    const QRegularExpression wide(
        options.regularExpression ? options.pattern : QRegularExpression::escape(options.pattern), flags);
    if (options.pattern.isEmpty() || !narrow.isValid()) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("The text or the expression to find is not valid."),
                    narrow.errorString());
    }
    QList<TextMatch> matches;
    for (quint64 offset = 0; offset < source.size() && matches.size() < options.maximumMatches; offset += CHUNK) {
        const auto block = source.read(offset, CHUNK + static_cast<qint64>(OVERLAP));
        const auto collect = [&](const QRegularExpression& expression, const QString& text, quint64 start, int unit) {
            auto iterator = expression.globalMatch(text);
            while (iterator.hasNext() && matches.size() < options.maximumMatches) {
                const auto match = iterator.next();
                const auto position = start + static_cast<quint64>(match.capturedStart()) * static_cast<quint64>(unit);
                // A match that starts in the overlap is found again in the next block.
                if (match.capturedLength() == 0 || position >= static_cast<quint64>(CHUNK)) {
                    continue;
                }
                auto value = match.captured().left(300);
                if (unit == 1) {
                    value = QString::fromUtf8(value.toLatin1());
                }
                matches << TextMatch{offset + position, value, unit == 2};
            }
        };
        collect(narrow, QString::fromLatin1(block), 0, 1);
        for (int shift = 0; shift < 2 && block.size() > 2; ++shift) { // UTF-16 can start anywhere.
            const auto units = (block.size() - shift) / 2;
            QString text(units, Qt::Uninitialized);
            std::memcpy(text.data(), block.constData() + shift, static_cast<size_t>(units) * 2);
            replaceLoneSurrogates(text);
            collect(wide, text, static_cast<quint64>(shift), 2);
        }
        USK_TRY(report(monitor, offset + CHUNK, source.size()));
    }
    std::ranges::sort(matches, {}, &TextMatch::offset);
    return matches;
}

Result<ContentMap> mapContent(const IByteSource& source, int parts, const IoMonitor& monitor)
{
    constexpr qsizetype BLOCK = 4096;
    ContentMap map;
    map.entropy.resize(std::max(1, parts));
    QList<int> counts(map.entropy.size(), 0);
    quint64 total = 0;
    quint64 empty = 0;
    quint64 random = 0;
    for (quint64 offset = 0; offset < source.size(); offset += CHUNK) {
        const auto data = source.read(offset, CHUNK);
        for (qsizetype start = 0; start < data.size(); start += BLOCK) {
            const auto size = std::min(BLOCK, data.size() - start);
            const double entropy = entropyOf(data.constData() + start, size);
            const auto part =
                static_cast<qsizetype>(static_cast<double>(offset + static_cast<quint64>(start)) /
                                       static_cast<double>(source.size()) * static_cast<double>(map.entropy.size()));
            map.entropy[part] += static_cast<float>(entropy);
            ++counts[part];
            ++total;
            empty += entropy == 0 ? 1 : 0;
            // 4096 random bytes have an entropy of about 7.95.
            random += entropy > 7.9 || (size < BLOCK && entropy > 6.5) ? 1 : 0;
        }
        USK_TRY(report(monitor, offset + CHUNK, source.size()));
    }
    for (qsizetype i = 0; i < counts.size(); ++i) {
        map.entropy[i] /= static_cast<float>(std::max(1, counts[i]));
    }
    if (total > 0) {
        map.empty = static_cast<double>(empty) / static_cast<double>(total);
        map.random = static_cast<double>(random) / static_cast<double>(total);
        map.data = total == empty + random ? 0 : 1 - map.empty - map.random;
    }
    return map;
}

} // namespace usk

#include "core/forensics/FormatParser.h"

#include "core/common/Units.h"

#include <QDateTime>
#include <QJsonArray>
#include <QMap>
#include <QSet>

#include <algorithm>
#include <array>

namespace usk {
namespace {

constexpr int MAXIMUM_ITEMS = 100'000;
constexpr int DISPLAYED_ITEMS = 500; ///< More fields would only slow the interface down.

QString hex(quint64 value)
{
    return "0x" + QString::number(value, 16);
}

/// Printable characters only: the text comes from an unknown file.
QString clean(const QByteArray& bytes)
{
    QString text;
    for (const QChar character : QString::fromUtf8(
             bytes.constData(), static_cast<int>(qstrnlen(bytes.constData(), static_cast<size_t>(bytes.size()))))) {
        text += character.isPrint() ? character : QChar(u'·');
    }
    return text.trimmed().left(200);
}

ParsedFile describe(QString format, QString extension, quint64 offset)
{
    ParsedFile file{std::move(format), std::move(extension)};
    file.root.name = file.format;
    file.root.offset = offset;
    return file;
}

ParsedFile finish(ParsedFile file, quint64 size, bool complete = true)
{
    file.size = size;
    file.root.size = size;
    file.complete = complete;
    return file;
}

/// Metadata of a photograph (TIFF structure of EXIF).
class ExifReader
{
public:
    ExifReader(const IByteSource& source, quint64 base, quint64 limit)
        : m_source(source), m_base(base), m_limit(limit), m_big(source.matches(base, "MM"))
    {
    }

    void read(Field& parent)
    {
        if (!m_big && !m_source.matches(m_base, "II")) {
            return;
        }
        readDirectory(parent, u32(4), 0);
    }

private:
    [[nodiscard]] quint16 u16(quint64 position) const
    {
        return m_big ? m_source.u16be(m_base + position) : m_source.u16le(m_base + position);
    }
    [[nodiscard]] quint32 u32(quint64 position) const
    {
        return m_big ? m_source.u32be(m_base + position) : m_source.u32le(m_base + position);
    }
    [[nodiscard]] double rational(quint64 position) const
    {
        const auto divisor = u32(position + 4);
        return divisor == 0 ? 0 : static_cast<double>(u32(position)) / divisor;
    }
    void readDirectory(Field& parent, quint64 position, int depth)
    {
        static const QMap<int, QString> names{
            {0x010e, "Description"},   {0x010f, "Camera maker"},  {0x0110, "Camera model"}, {0x0112, "Orientation"},
            {0x0131, "Software"},      {0x0132, "Modified"},      {0x013b, "Artist"},       {0x8298, "Copyright"},
            {0x829a, "Exposure time"}, {0x829d, "Aperture"},      {0x8827, "ISO"},          {0x9003, "Taken"},
            {0x9004, "Digitized"},     {0x920a, "Focal length"},  {0xa002, "Width"},        {0xa003, "Height"},
            {0xa430, "Owner"},         {0xa431, "Serial number"}, {0xa434, "Lens"}};
        static const QMap<int, QString> gpsNames{{1, "Latitude reference"}, {2, "Latitude"}, {3, "Longitude reference"},
                                                 {4, "Longitude"},          {6, "Altitude"}, {29, "GPS date"}};
        if (depth > 3 || position == 0 || m_base + position + 2 > m_limit) {
            return;
        }
        const int count = std::min<int>(u16(position), 200);
        for (int i = 0; i < count; ++i) {
            const auto entry = position + 2 + static_cast<quint64>(i) * 12;
            const auto tag = u16(entry);
            const auto type = u16(entry + 2);
            const auto items = u32(entry + 4);
            if (tag == 0x8769 || tag == 0x8825) {
                auto& directory = parent.add(tag == 0x8769 ? "EXIF" : "GPS", {}, m_base + entry, 12);
                m_gps = tag == 0x8825;
                readDirectory(directory, u32(entry + 8), depth + 1);
                m_gps = false;
                continue;
            }
            const auto& table = m_gps ? gpsNames : names;
            if (!table.contains(tag)) {
                continue;
            }
            static constexpr std::array<int, 11> sizes{0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8};
            const auto unit = type < sizes.size() ? static_cast<quint64>(sizes[type]) : 0;
            const quint64 size = unit * std::min<quint32>(items, 4096);
            const quint64 location = size > 4 ? u32(entry + 8) : entry + 8;
            QString value;
            switch (type) {
            case 2:
                value = clean(m_source.read(m_base + location, static_cast<qint64>(size)));
                break;
            case 3:
                value = QString::number(u16(location));
                break;
            case 4:
                value = QString::number(u32(location));
                break;
            case 5:
                if (m_gps && items == 3) { // Degrees, minutes, seconds.
                    value = QString::number(
                        rational(location) + rational(location + 8) / 60 + rational(location + 16) / 3600, 'f', 6);
                } else {
                    value = QString::number(rational(location), 'g', 6);
                }
                break;
            default:
                continue;
            }
            parent.add(table[tag], value, m_base + location, size);
        }
    }

    const IByteSource& m_source;
    quint64 m_base;
    quint64 m_limit;
    bool m_big;
    bool m_gps{false};
};

class JpegParser final : public IFormatParser
{
public:
    QByteArray magic() const override { return "\xff\xd8\xff"; }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        auto file = describe("JPEG image", "jpg", offset);
        quint64 position = offset + 2;
        bool hasFrame = false;
        for (int i = 0; i < 1000 && position + 4 <= limit; ++i) {
            if (s.u8(position) != 0xff) {
                return std::nullopt;
            }
            const auto marker = s.u8(position + 1);
            if (marker == 0xff) {
                ++position;
                continue;
            }
            const quint64 length = s.u16be(position + 2);
            if (marker < 0xc0 || length < 2 || position + 2 + length > limit) {
                return std::nullopt;
            }
            auto& segment =
                file.root.add(QString("Segment 0x%1").arg(marker, 2, 16, QChar('0')), {}, position, length + 2);
            if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 && marker != 0xc8 && marker != 0xcc) {
                segment.name = "Frame";
                segment.add("Dimensions", QString("%1 × %2").arg(s.u16be(position + 7)).arg(s.u16be(position + 5)),
                            position + 5, 4);
                hasFrame = true;
            } else if (marker == 0xe1 && s.matches(position + 4, QByteArray("Exif\0\0", 6))) {
                segment.name = "EXIF metadata";
                ExifReader(s, position + 10, position + 2 + length).read(segment);
            } else if (marker == 0xfe) {
                segment.name = "Comment";
                segment.value = clean(s.read(position + 4, static_cast<qint64>(length - 2)));
            }
            position += 2 + length;
            if (marker == 0xda) {
                return hasFrame ? std::optional(finishScan(std::move(file), s, offset, position, limit)) : std::nullopt;
            }
        }
        return std::nullopt;
    }

private:
    /// Searches the end of the compressed data: a marker that is neither escaped nor a restart.
    static ParsedFile finishScan(ParsedFile file, const IByteSource& s, quint64 offset, quint64 position, quint64 limit)
    {
        limit = std::min(limit, offset + 64 * MiB);
        const auto start = position;
        while (auto found = s.find("\xff", position, limit)) {
            const auto marker = s.u8(*found + 1);
            if (marker == 0xd9) {
                file.root.add("Compressed data", {}, start, *found - start);
                return finish(std::move(file), *found + 2 - offset);
            }
            const bool data = marker == 0x00 || marker == 0xff || (marker >= 0xd0 && marker <= 0xd7);
            // A progressive image has several scans, each with its own tables.
            const bool segment = marker == 0xc4 || marker == 0xda || marker == 0xdb || marker == 0xdd;
            if (!data && !segment) {
                return finish(std::move(file), *found - offset, false); // The file is fragmented.
            }
            position = *found + (segment ? 2 + s.u16be(*found + 2) : marker == 0xff ? 1 : 2);
        }
        return finish(std::move(file), limit - offset, false);
    }
};

class PngParser final : public IFormatParser
{
public:
    QByteArray magic() const override { return QByteArray("\x89PNG\r\n\x1a\n", 8); }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        auto file = describe("PNG image", "png", offset);
        if (!s.matches(offset + 12, "IHDR")) {
            return std::nullopt;
        }
        quint64 position = offset + 8;
        for (int i = 0; i < MAXIMUM_ITEMS && position + 12 <= limit; ++i) {
            const quint64 length = s.u32be(position);
            const auto type = s.read(position + 4, 4);
            const bool valid = std::ranges::all_of(type, [](char c) { return QChar(c).isLetter(); });
            if (!valid || position + 12 + length > limit) {
                return finish(std::move(file), position - offset, false);
            }
            if (i < DISPLAYED_ITEMS) {
                auto& chunk = file.root.add(QString::fromLatin1(type), {}, position, length + 12);
                if (type == "IHDR") {
                    chunk.add("Dimensions", QString("%1 × %2").arg(s.u32be(position + 8)).arg(s.u32be(position + 12)),
                              position + 8, 8);
                    chunk.add("Bits per channel", QString::number(s.u8(position + 16)), position + 16, 1);
                } else if (type == "tEXt" || type == "iTXt") {
                    chunk.value = clean(
                        s.read(position + 8, static_cast<qint64>(std::min<quint64>(length, 300))).replace('\0', ' '));
                } else if (type == "tIME") {
                    chunk.value = QString("%1-%2-%3")
                                      .arg(s.u16be(position + 8))
                                      .arg(s.u8(position + 10), 2, 10, QChar('0'))
                                      .arg(s.u8(position + 11), 2, 10, QChar('0'));
                }
            }
            position += 12 + length;
            if (type == "IEND") {
                return finish(std::move(file), position - offset);
            }
        }
        return std::nullopt;
    }
};

class GifParser final : public IFormatParser
{
public:
    QByteArray magic() const override { return "GIF8"; }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        const auto version = s.read(offset, 6);
        if (version != "GIF87a" && version != "GIF89a") {
            return std::nullopt;
        }
        auto file = describe("GIF image", "gif", offset);
        file.root.add("Version", QString::fromLatin1(version), offset, 6);
        file.root.add("Dimensions", QString("%1 × %2").arg(s.u16le(offset + 6)).arg(s.u16le(offset + 8)), offset + 6,
                      4);
        const auto table = [&s](quint64 position) -> quint64 {
            const auto flags = s.u8(position);
            return flags & 0x80 ? 3ULL << ((flags & 7) + 1) : 0;
        };
        quint64 position = offset + 13 + table(offset + 10);
        const auto skipBlocks = [&] {
            for (int i = 0; i < MAXIMUM_ITEMS * 10 && position < limit; ++i) {
                const auto length = s.u8(position++);
                if (length == 0) {
                    return;
                }
                position += length;
            }
        };
        int images = 0;
        for (int i = 0; i < MAXIMUM_ITEMS && position < limit; ++i) {
            switch (s.u8(position)) {
            case 0x21:
                position += 2;
                skipBlocks();
                break;
            case 0x2c:
                ++images;
                position += 10 + table(position + 9) + 1;
                skipBlocks();
                break;
            case 0x3b:
                file.root.add("Images", QString::number(images), offset, 0);
                return images > 0 ? std::optional(finish(std::move(file), position + 1 - offset)) : std::nullopt;
            default:
                return std::nullopt;
            }
        }
        return std::nullopt;
    }
};

class BmpParser final : public IFormatParser
{
public:
    QByteArray magic() const override { return "BM"; }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        const quint64 size = s.u32le(offset + 2);
        const auto header = s.u32le(offset + 14);
        const auto planes = s.u16le(offset + 26);
        const auto bits = s.u16le(offset + 28);
        if (s.u32le(offset + 6) != 0 || header < 40 || header > 124 || planes != 1 || bits > 32 || bits == 0 ||
            size < 54 || offset + size > limit || s.u32le(offset + 10) >= size) {
            return std::nullopt;
        }
        auto file = describe("BMP image", "bmp", offset);
        file.root.add(
            "Dimensions",
            QString("%1 × %2").arg(s.u32le(offset + 18)).arg(std::abs(static_cast<qint32>(s.u32le(offset + 22)))),
            offset + 18, 8);
        file.root.add("Bits per pixel", QString::number(bits), offset + 28, 2);
        return finish(std::move(file), size);
    }
};

class RiffParser final : public IFormatParser
{
public:
    QByteArray magic() const override { return "RIFF"; }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        static const QMap<QByteArray, std::pair<QString, QString>> types{
            {"WAVE", {"WAV audio", "wav"}}, {"AVI ", {"AVI video", "avi"}}, {"WEBP", {"WebP image", "webp"}}};
        const auto type = s.read(offset + 8, 4);
        const quint64 size = 8ULL + s.u32le(offset + 4);
        if (!types.contains(type) || size < 20 || offset + size > limit) {
            return std::nullopt;
        }
        auto file = describe(types[type].first, types[type].second, offset);
        quint64 position = offset + 12;
        for (int i = 0; i < DISPLAYED_ITEMS && position + 8 <= offset + size; ++i) {
            const quint64 length = s.u32le(position + 4);
            const auto name = s.read(position, 4);
            auto& chunk = file.root.add(clean(name), {}, position, length + 8);
            if (name == "fmt ") {
                chunk.add("Channels", QString::number(s.u16le(position + 10)), position + 10, 2);
                chunk.add("Sample rate", QString::number(s.u32le(position + 12)), position + 12, 4);
                chunk.add("Bits per sample", QString::number(s.u16le(position + 22)), position + 22, 2);
            }
            position += 8 + length + (length & 1);
        }
        return finish(std::move(file), size);
    }
};

class PdfParser final : public IFormatParser
{
public:
    QByteArray magic() const override { return "%PDF-"; }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        auto file = describe("PDF document", "pdf", offset);
        file.root.add("Version", clean(s.read(offset + 5, 3)), offset + 5, 3);
        limit = std::min(limit, offset + 512 * MiB);
        // Each modification adds an end marker: the last one before the next document counts.
        if (const auto next = s.find("%PDF-", offset + 5, limit)) {
            limit = *next;
        }
        std::optional<quint64> end;
        int revisions = 0;
        auto from = offset;
        while (const auto found = s.find("%%EOF", from, limit)) {
            if (end && *found - *end > 16 * MiB) {
                break;
            }
            from = *found + 5;
            end = *found + 5;
            ++revisions;
        }
        if (!end) {
            return std::nullopt;
        }
        file.root.add("Revisions", QString::number(revisions), *end - 5, 5);
        for (const char* key : {"/Title", "/Author", "/Creator", "/Producer", "/CreationDate"}) {
            if (const auto found = s.find(QByteArray(key) + "(", offset, *end)) {
                const auto start = *found + qstrlen(key) + 1;
                const auto text = s.read(start, 200);
                file.root.add(QString(key).mid(1), clean(text.left(std::max<qsizetype>(0, text.indexOf(')')))), start,
                              0);
            }
        }
        const auto after = s.read(*end, 2);
        const int newline = after.startsWith("\r\n") ? 2 : after.startsWith('\n') || after.startsWith('\r') ? 1 : 0;
        return finish(std::move(file), *end + static_cast<quint64>(newline) - offset);
    }
};

class ZipParser final : public IFormatParser
{
public:
    QByteArray magic() const override { return "PK\x03\x04"; }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        auto file = describe("ZIP archive", "zip", offset);
        limit = std::min(limit, offset + 2 * GiB);
        // The central directory at the end gives its own position, which proves that the end
        // belongs to this archive and not to another one.
        quint64 from = offset;
        while (const auto found = s.find("PK\x05\x06", from, limit)) {
            from = *found + 4;
            const quint64 directorySize = s.u32le(*found + 12);
            const quint64 directory = s.u32le(*found + 16);
            if (offset + directory + directorySize != *found || !s.matches(offset + directory, "PK\x01\x02")) {
                continue;
            }
            const int entries = s.u16le(*found + 10);
            quint64 position = offset + directory;
            QSet<QString> names;
            QString mimetype;
            for (int i = 0; i < entries && s.matches(position, "PK\x01\x02"); ++i) {
                const auto nameLength = s.u16le(position + 28);
                const auto name = clean(s.read(position + 46, nameLength));
                names << name;
                if (name == "mimetype") {
                    const quint64 local = offset + s.u32le(position + 42);
                    mimetype = clean(s.read(local + 30 + s.u16le(local + 26) + s.u16le(local + 28),
                                            std::min<quint32>(s.u32le(position + 24), 100)));
                }
                if (i < DISPLAYED_ITEMS) {
                    file.root.add(name, QString::number(s.u32le(position + 24)) + " B", position, 46ULL + nameLength);
                }
                position += 46ULL + nameLength + s.u16le(position + 30) + s.u16le(position + 32);
            }
            refine(file, names, mimetype);
            return finish(std::move(file), *found + 22 + s.u16le(*found + 20) - offset);
        }
        return std::nullopt;
    }

private:
    /// Many document formats are ZIP archives.
    static void refine(ParsedFile& file, const QSet<QString>& names, const QString& mimetype)
    {
        static const QList<std::array<const char*, 3>> contents{
            {"word/document.xml", "Word document", "docx"},
            {"xl/workbook.xml", "Excel workbook", "xlsx"},
            {"ppt/presentation.xml", "PowerPoint presentation", "pptx"},
            {"AndroidManifest.xml", "Android package", "apk"},
            {"META-INF/MANIFEST.MF", "Java archive", "jar"}};
        static const QList<std::array<const char*, 3>> types{
            {"application/vnd.oasis.opendocument.text", "OpenDocument text", "odt"},
            {"application/vnd.oasis.opendocument.spreadsheet", "OpenDocument spreadsheet", "ods"},
            {"application/vnd.oasis.opendocument.presentation", "OpenDocument presentation", "odp"},
            {"application/epub+zip", "EPUB book", "epub"}};
        for (const auto& [name, format, extension] : contents) {
            if (names.contains(name)) {
                file.format = format;
                file.extension = extension;
                return;
            }
        }
        for (const auto& [type, format, extension] : types) {
            if (mimetype == type) {
                file.format = format;
                file.extension = extension;
            }
        }
    }
};

class Mp4Parser final : public IFormatParser
{
public:
    QByteArray magic() const override { return "ftyp"; }
    int magicOffset() const override { return 4; }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        static const QSet<QByteArray> known{"ftyp", "moov", "mdat", "free", "skip", "wide", "udta",
                                            "meta", "uuid", "moof", "mfra", "sidx", "styp", "pdin"};
        const auto brand = s.read(offset + 8, 4);
        const bool heic = brand == "heic" || brand == "heix" || brand == "mif1";
        const bool quickTime = brand == "qt  ";
        auto file = heic        ? describe("HEIF image", "heic", offset)
                    : quickTime ? describe("QuickTime video", "mov", offset)
                                : describe("MP4 video", "mp4", offset);
        file.root.add("Brand", clean(brand), offset + 8, 4);
        quint64 position = offset;
        bool content = false;
        for (int i = 0; i < MAXIMUM_ITEMS && position + 8 <= limit; ++i) {
            quint64 length = s.u32be(position);
            const auto type = s.read(position + 4, 4);
            if (!known.contains(type)) {
                break;
            }
            if (length == 1) {
                length = s.u64be(position + 8);
            }
            if (length < 8 || length > limit - position) {
                break;
            }
            if (i < DISPLAYED_ITEMS) {
                file.root.add(QString::fromLatin1(type), {}, position, length);
            }
            content = content || type == "moov" || type == "moof" || type == "meta";
            position += length;
        }
        return content ? std::optional(finish(std::move(file), position - offset)) : std::nullopt;
    }
};

class SqliteParser final : public IFormatParser
{
public:
    QByteArray magic() const override { return QByteArray("SQLite format 3\0", 16); }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        const quint64 page = s.u16be(offset + 16) == 1 ? 65536 : s.u16be(offset + 16);
        const quint64 pages = s.u32be(offset + 28);
        if (page < 512 || (page & (page - 1)) != 0 || pages == 0 || page * pages > limit - offset) {
            return std::nullopt;
        }
        auto file = describe("SQLite database", "sqlite", offset);
        file.root.add("Page size", QString::number(page), offset + 16, 2);
        file.root.add("Pages", QString::number(pages), offset + 28, 4);
        file.root.add("Free pages", QString::number(s.u32be(offset + 36)), offset + 36, 4);
        return finish(std::move(file), page * pages);
    }
};

class ElfParser final : public IFormatParser
{
public:
    QByteArray magic() const override
    {
        return "\x7f"
               "ELF";
    }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        const auto width = s.u8(offset + 4);
        const bool little = s.u8(offset + 5) == 1;
        if ((width != 1 && width != 2) || !little || s.u8(offset + 6) != 1) {
            return std::nullopt; // Big-endian programs are not decoded.
        }
        static const QMap<int, QString> machines{
            {3, "x86"}, {40, "ARM"}, {62, "x86-64"}, {183, "AArch64"}, {243, "RISC-V"}};
        static const QMap<int, QString> types{{1, "Object"}, {2, "Program"}, {3, "Shared object"}, {4, "Core dump"}};
        auto file = describe("ELF program", "elf", offset);
        file.root.add("Class", width == 2 ? "64-bit" : "32-bit", offset + 4, 1);
        file.root.add("Type", types.value(s.u16le(offset + 16), "?"), offset + 16, 2);
        file.root.add("Machine", machines.value(s.u16le(offset + 18), hex(s.u16le(offset + 18))), offset + 18, 2);
        const quint64 table = width == 2 ? s.u64le(offset + 40) : s.u32le(offset + 32);
        const quint64 entry = s.u16le(offset + (width == 2 ? 58 : 46));
        const quint64 count = s.u16le(offset + (width == 2 ? 60 : 48));
        const quint64 size = table + entry * count;
        file.root.add("Sections", QString::number(count), offset + (width == 2 ? 60 : 48), 2);
        if (table == 0 || table > limit - offset || size > limit - offset) {
            return std::nullopt;
        }
        return finish(std::move(file), size);
    }
};

class PeParser final : public IFormatParser
{
public:
    QByteArray magic() const override { return "MZ"; }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        const quint64 header = offset + s.u32le(offset + 60);
        if (header + 24 > limit || !s.matches(header, QByteArray("PE\0\0", 4))) {
            return std::nullopt;
        }
        const int sections = s.u16le(header + 6);
        const quint64 table = header + 24 + s.u16le(header + 20);
        if (sections == 0 || sections > 96) {
            return std::nullopt;
        }
        const bool library = (s.u16le(header + 22) & 0x2000) != 0;
        auto file = describe(library ? "Windows library" : "Windows program", library ? "dll" : "exe", offset);
        file.root.add("Compiled", QDateTime::fromSecsSinceEpoch(s.u32le(header + 8), Qt::UTC).toString(Qt::ISODate),
                      header + 8, 4);
        quint64 end = 0;
        for (int i = 0; i < sections; ++i) {
            const auto section = table + static_cast<quint64>(i) * 40;
            const quint64 size = s.u32le(section + 16);
            const quint64 start = s.u32le(section + 20);
            file.root.add(clean(s.read(section, 8)), {}, offset + start, size);
            end = std::max(end, start + size);
        }
        return end == 0 || end > limit - offset ? std::nullopt : std::optional(finish(std::move(file), end));
    }
};

class SevenZipParser final : public IFormatParser
{
public:
    QByteArray magic() const override { return QByteArray("7z\xbc\xaf\x27\x1c", 6); }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        const quint64 position = s.u64le(offset + 12);
        const quint64 length = s.u64le(offset + 20);
        const quint64 available = limit - offset;
        if (position > available || length > available || 32 + position + length > available || length == 0) {
            return std::nullopt;
        }
        auto file = describe("7-Zip archive", "7z", offset);
        file.root.add("Version", QString("%1.%2").arg(s.u8(offset + 6)).arg(s.u8(offset + 7)), offset + 6, 2);
        return finish(std::move(file), 32 + position + length);
    }
};

class OggParser final : public IFormatParser
{
public:
    QByteArray magic() const override { return QByteArray("OggS\0\x02", 6); }
    std::optional<ParsedFile> parse(const IByteSource& s, quint64 offset, quint64 limit) const override
    {
        auto file = describe("Ogg media", "ogg", offset);
        quint64 position = offset;
        for (int i = 0; i < MAXIMUM_ITEMS * 10 && position + 27 <= limit && s.matches(position, "OggS"); ++i) {
            const auto segments = s.u8(position + 26);
            quint64 length = 27ULL + segments;
            for (const char value : s.read(position + 27, segments)) {
                length += static_cast<quint8>(value);
            }
            if (position + length > limit) {
                break;
            }
            position += length;
        }
        return position > offset ? std::optional(finish(std::move(file), position - offset)) : std::nullopt;
    }
};

} // namespace

const Field* Field::find(const QString& wanted) const
{
    if (name == wanted) {
        return this;
    }
    for (const auto& child : children) {
        if (const auto* found = child.find(wanted)) {
            return found;
        }
    }
    return nullptr;
}

QJsonObject Field::toJson() const
{
    QJsonObject object{{"name", name}, {"offset", QString::number(offset)}, {"size", QString::number(size)}};
    if (!value.isEmpty()) {
        object["value"] = value;
    }
    if (!children.isEmpty()) {
        QJsonArray array;
        for (const auto& child : children) {
            array << child.toJson();
        }
        object["fields"] = array;
    }
    return object;
}

const FormatRegistry& FormatRegistry::instance()
{
    static const FormatRegistry registry;
    return registry;
}

FormatRegistry::FormatRegistry()
{
    m_parsers.push_back(std::make_unique<JpegParser>());
    m_parsers.push_back(std::make_unique<PngParser>());
    m_parsers.push_back(std::make_unique<GifParser>());
    m_parsers.push_back(std::make_unique<PdfParser>());
    m_parsers.push_back(std::make_unique<ZipParser>());
    m_parsers.push_back(std::make_unique<Mp4Parser>());
    m_parsers.push_back(std::make_unique<RiffParser>());
    m_parsers.push_back(std::make_unique<OggParser>());
    m_parsers.push_back(std::make_unique<SqliteParser>());
    m_parsers.push_back(std::make_unique<SevenZipParser>());
    m_parsers.push_back(std::make_unique<ElfParser>());
    m_parsers.push_back(std::make_unique<PeParser>());
    m_parsers.push_back(std::make_unique<BmpParser>());
}

std::optional<ParsedFile> FormatRegistry::parse(const IByteSource& source, quint64 offset) const
{
    for (const auto& parser : m_parsers) {
        if (source.matches(offset + static_cast<quint64>(parser->magicOffset()), parser->magic())) {
            if (auto file = parser->parse(source, offset, source.size())) {
                return file;
            }
        }
    }
    return std::nullopt;
}

QStringList FormatRegistry::extensions() const
{
    return {"jpg", "png", "gif", "bmp", "webp", "heic", "pdf", "docx", "xlsx", "pptx",   "odt", "ods", "odp", "epub",
            "zip", "7z",  "jar", "apk", "mp4",  "mov",  "avi", "wav",  "ogg",  "sqlite", "elf", "exe", "dll"};
}

QString hexDump(const IByteSource& source, quint64 offset, int length)
{
    QString text;
    for (int row = 0; row < length; row += 16) {
        const auto bytes = source.read(offset + static_cast<quint64>(row), std::min(16, length - row));
        if (bytes.isEmpty()) {
            break;
        }
        QString characters;
        for (const char byte : bytes) {
            characters += byte >= 0x20 && byte < 0x7f ? QChar(byte) : QChar('.');
        }
        text += QString("%1  %2  %3\n")
                    .arg(offset + static_cast<quint64>(row), 10, 16, QChar('0'))
                    .arg(QString::fromLatin1(bytes.toHex(' ')), -47)
                    .arg(characters);
    }
    return text;
}

} // namespace usk

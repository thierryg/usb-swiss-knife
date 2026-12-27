#include "core/storage/FilesystemCatalog.h"

#include "core/common/Units.h"

#include <QRegularExpression>

#include <algorithm>

namespace usk {
namespace {

constexpr auto MICROSOFT_DATA = "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7";
constexpr auto LINUX_DATA = "0FC63DAF-8483-4772-8E79-3D69D8477DE4";

QList<FormatOption::Choice> sizeChoices(std::initializer_list<int> sizes)
{
    QList<FormatOption::Choice> choices{{"auto", {}}};
    for (const int size : sizes) {
        choices << FormatOption::Choice{QString::number(size),
                                        size < 1024 ? QString("%1 B").arg(size) : QString("%1 KiB").arg(size / 1024)};
    }
    return choices;
}

FormatOption choice(QString id, Message title, QString defaultValue, QList<FormatOption::Choice> choices,
                    std::function<QStringList(const QString&, int)> arguments)
{
    return {std::move(id),
            std::move(title),
            FormatOption::Kind::Choice,
            std::move(defaultValue),
            std::move(choices),
            0,
            0,
            std::move(arguments)};
}

/// @param arguments added when the switch is in the position opposite to its default.
FormatOption toggle(QString id, Message title, bool enabled, QStringList arguments)
{
    return {std::move(id),
            std::move(title),
            FormatOption::Kind::Switch,
            enabled ? "yes" : "no",
            {},
            0,
            0,
            [arguments = std::move(arguments)](const QString&, int) { return arguments; }};
}

FormatOption::Choice plain(const char* value)
{
    return {value, value};
}

QList<FormatOption> extOptions(bool journal)
{
    QList<FormatOption> options{
        choice("block", USK_TEXT("Block size"), "auto", sizeChoices({1024, 2048, 4096}),
               [](const QString& v, int) {
                   return QStringList{"-b", v};
               }),
        {"reserved", USK_TEXT("Space reserved for root (%)"), FormatOption::Kind::Number, "0", {}, 0, 50, {}},
        choice("usage", USK_TEXT("Usage profile"), "auto",
               {{"auto", {}}, plain("small"), plain("news"), plain("largefile"), plain("largefile4")},
               [](const QString& v, int) {
                   return QStringList{"-T", v};
               }),
        toggle("lazy", USK_TEXT("Finish the initialization in the background"), true,
               {"-E", "lazy_itable_init=0,lazy_journal_init=0"}),
        toggle("check", USK_TEXT("Search for bad blocks (slow)"), false, {"-c"}),
    };
    if (journal) {
        options << toggle("journal", USK_TEXT("Journal (safer, more writes)"), true, {"-O", "^has_journal"});
    }
    return options;
}

QList<Filesystem> build()
{
    QList<Filesystem> list;

    Filesystem fat;
    fat.id = "vfat";
    fat.name = "FAT32";
    fat.program = "mkfs.vfat";
    fat.summary = USK_TEXT("Works everywhere. Files are limited to 4 GB.");
    fat.labelLength = 11;
    fat.uppercaseLabel = true;
    fat.minimumSize = 1 * MiB;
    fat.maximumFileSize = 4 * GiB - 1;
    fat.gptType = MICROSOFT_DATA;
    fat.mbrType = "0c";
    fat.wholeDiskArguments = {"-I"};
    fat.labelOption = "-n";
    fat.options = {
        choice("fat", USK_TEXT("FAT size"), "32", {plain("32"), plain("16"), plain("12")}, {}),
        choice("cluster", USK_TEXT("Cluster size"), "auto", sizeChoices({512, 4096, 8192, 16384, 32768, 65536}),
               [](const QString& v, int sector) {
                   return QStringList{"-s", QString::number(std::max(1, v.toInt() / sector))};
               }),
        {"serial",
         USK_TEXT("Volume serial number"),
         FormatOption::Kind::Hexadecimal,
         "",
         {},
         0,
         8,
         [](const QString& v, int) {
             return QStringList{"-i", v};
         }},
        toggle("check", USK_TEXT("Search for bad blocks (slow)"), false, {"-c"}),
    };
    list << fat;

    Filesystem exfat;
    exfat.id = "exfat";
    exfat.name = "exFAT";
    exfat.program = "mkfs.exfat";
    exfat.summary = USK_TEXT("Large files on Linux, Windows and macOS. The best choice for sharing.");
    exfat.labelLength = 15;
    exfat.minimumSize = 8 * MiB;
    exfat.gptType = MICROSOFT_DATA;
    exfat.mbrType = "07";
    exfat.labelOption = "-L";
    exfat.options = {
        choice("cluster", USK_TEXT("Cluster size"), "auto",
               sizeChoices({4096, 32768, 65536, 131072, 262144, 524288, 1048576}),
               [](const QString& v, int) {
                   return QStringList{"-c", v};
               }),
        toggle("full", USK_TEXT("Write zeros on the whole volume (slow)"), false, {"-f"}),
    };
    list << exfat;

    Filesystem ntfs;
    ntfs.id = "ntfs";
    ntfs.name = "NTFS";
    ntfs.program = "mkfs.ntfs";
    ntfs.summary = USK_TEXT("Native format of Windows. macOS can only read it.");
    ntfs.labelLength = 32;
    ntfs.minimumSize = 8 * MiB;
    ntfs.gptType = MICROSOFT_DATA;
    ntfs.mbrType = "07";
    ntfs.baseArguments = {"--force"};
    ntfs.labelOption = "-L";
    ntfs.options = {
        choice("cluster", USK_TEXT("Cluster size"), "auto",
               sizeChoices({512, 1024, 2048, 4096, 8192, 16384, 32768, 65536}),
               [](const QString& v, int) {
                   return QStringList{"-c", v};
               }),
        toggle("compression", USK_TEXT("Compress the new files"), false, {"-C"}),
        toggle("indexing", USK_TEXT("Allow the indexing by Windows"), true, {"-I"}),
        toggle("quick", USK_TEXT("Quick format, without bad block search"), true, {}),
    };
    list << ntfs;

    for (const auto& [id, name, summary, journal] :
         {std::tuple{"ext4", "ext4", USK_TEXT("Standard format of Linux."), true},
          std::tuple{"ext3", "ext3", USK_TEXT("Older format of Linux, with a journal."), false},
          std::tuple{"ext2", "ext2", USK_TEXT("Older format of Linux, without a journal: fewer writes."), false}}) {
        Filesystem ext;
        ext.id = id;
        ext.name = name;
        ext.program = QString("mkfs.") + id;
        ext.summary = summary;
        ext.labelLength = 16;
        ext.minimumSize = 2 * MiB;
        ext.posixOwner = true;
        ext.gptType = LINUX_DATA;
        ext.mbrType = "83";
        ext.baseArguments = {"-F", "-q"};
        ext.labelOption = "-L";
        ext.options = extOptions(journal);
        list << ext;
    }

    Filesystem btrfs;
    btrfs.id = "btrfs";
    btrfs.name = "Btrfs";
    btrfs.program = "mkfs.btrfs";
    btrfs.summary = USK_TEXT("Linux, with checksums, snapshots and compression.");
    btrfs.labelLength = 255;
    btrfs.minimumSize = 120 * MiB;
    btrfs.posixOwner = true;
    btrfs.gptType = LINUX_DATA;
    btrfs.mbrType = "83";
    btrfs.baseArguments = {"--force", "--quiet"};
    btrfs.labelOption = "-L";
    btrfs.options = {
        choice("checksum", USK_TEXT("Checksum"), "crc32c",
               {plain("crc32c"), plain("xxhash"), plain("sha256"), plain("blake2")},
               [](const QString& v, int) {
                   return QStringList{"--checksum", v};
               }),
        choice("metadata", USK_TEXT("Copies of the metadata"), "auto", {{"auto", {}}, plain("single"), plain("dup")},
               [](const QString& v, int) {
                   return QStringList{"--metadata", v};
               }),
    };
    list << btrfs;

    Filesystem xfs;
    xfs.id = "xfs";
    xfs.name = "XFS";
    xfs.program = "mkfs.xfs";
    xfs.summary = USK_TEXT("Linux, for large files and large drives.");
    xfs.labelLength = 12;
    xfs.minimumSize = 300 * MiB;
    xfs.posixOwner = true;
    xfs.gptType = LINUX_DATA;
    xfs.mbrType = "83";
    xfs.baseArguments = {"-f", "-q"};
    xfs.labelOption = "-L";
    xfs.options = {
        choice("block", USK_TEXT("Block size"), "auto", sizeChoices({1024, 2048, 4096}),
               [](const QString& v, int) {
                   return QStringList{"-b", "size=" + v};
               }),
        toggle("reflink", USK_TEXT("Instant copies (reflink)"), true, {"-m", "reflink=0"}),
    };
    list << xfs;

    Filesystem f2fs;
    f2fs.id = "f2fs";
    f2fs.name = "F2FS";
    f2fs.program = "mkfs.f2fs";
    f2fs.summary = USK_TEXT("Linux, designed for flash memory.");
    f2fs.labelLength = 255;
    f2fs.minimumSize = 52 * MiB;
    f2fs.posixOwner = true;
    f2fs.gptType = LINUX_DATA;
    f2fs.mbrType = "83";
    f2fs.baseArguments = {"-f", "-q"};
    f2fs.labelOption = "-l";
    f2fs.options = {
        toggle("compression", USK_TEXT("Support for compressed files"), false, {"-O", "extra_attr,compression"}),
    };
    list << f2fs;

    Filesystem udf;
    udf.id = "udf";
    udf.name = "UDF";
    udf.program = "mkudffs";
    udf.summary = USK_TEXT("Open standard for Linux, Windows and macOS, without a limit of file size.");
    udf.labelLength = 30;
    udf.minimumSize = 8 * MiB;
    udf.gptType = MICROSOFT_DATA;
    udf.mbrType = "07";
    udf.baseArguments = {"--media-type=hd"};
    udf.labelOption = "-l";
    udf.options = {
        choice("revision", USK_TEXT("UDF revision"), "2.01", {plain("2.01"), plain("1.50"), plain("1.02")},
               [](const QString& v, int) { return QStringList{"--udfrev=" + v}; }),
    };
    list << udf;
    return list;
}

QString valueOf(const FormatOption& option, const OptionValues& values)
{
    return values.value(option.id, option.defaultValue);
}

bool isValidValue(const FormatOption& option, const QString& value)
{
    switch (option.kind) {
    case FormatOption::Kind::Choice:
        return std::ranges::any_of(option.choices, [&](const auto& item) { return item.value == value; });
    case FormatOption::Kind::Switch:
        return value == "yes" || value == "no";
    case FormatOption::Kind::Number: {
        bool valid = false;
        const int number = value.toInt(&valid);
        return valid && number >= option.minimum && number <= option.maximum;
    }
    case FormatOption::Kind::Hexadecimal: {
        static const QRegularExpression pattern("^[0-9a-fA-F]*$");
        return value.isEmpty() || (value.size() == option.maximum && pattern.match(value).hasMatch());
    }
    }
    return false;
}

const QRegularExpression& forbiddenCharacters(const Filesystem& filesystem)
{
    static const QRegularExpression fat(R"([^\x20-\x7e]|[*?.,;:/\\|+=<>\[\]"])");
    static const QRegularExpression common(R"([\x00-\x1f\x7f/\\"])");
    return filesystem.id == "vfat" ? fat : common;
}

/// The limits are in bytes on Linux file systems, and in UTF-16 units on the others.
qsizetype labelSize(const Filesystem& filesystem, const QString& label)
{
    return filesystem.posixOwner ? label.toUtf8().size() : label.size();
}

} // namespace

const QList<Filesystem>& FilesystemCatalog::all()
{
    static const QList<Filesystem> catalog = build();
    return catalog;
}

const Filesystem* FilesystemCatalog::find(const QString& id)
{
    const auto& list = all();
    const auto found = std::ranges::find(list, id, &Filesystem::id);
    return found != list.end() ? &*found : nullptr;
}

Status FilesystemCatalog::validate(const Filesystem& filesystem, const QString& label, const OptionValues& options,
                                   quint64 size)
{
    if (labelSize(filesystem, label) > filesystem.labelLength) {
        return fail(ErrorCode::InvalidArgument, {USK_TEXT("The name is too long for %1: the limit is %2 characters."),
                                                 {filesystem.name, QString::number(filesystem.labelLength)}});
    }
    // A name that starts with a dash would be read as an option.
    if (label.contains(forbiddenCharacters(filesystem)) || label.startsWith(u'-')) {
        return fail(ErrorCode::InvalidArgument,
                    {USK_TEXT("The name contains a character that %1 does not accept."), {filesystem.name}});
    }
    if (size > 0 && size < filesystem.minimumSize) {
        return fail(ErrorCode::InvalidArgument,
                    {USK_TEXT("%1 needs at least %2."), {filesystem.name, formatSize(filesystem.minimumSize)}});
    }
    for (auto it = options.cbegin(); it != options.cend(); ++it) {
        const auto option = std::ranges::find(filesystem.options, it.key(), &FormatOption::id);
        if (option == filesystem.options.end() || !isValidValue(*option, it.value())) {
            return fail(ErrorCode::InvalidArgument,
                        {USK_TEXT("Invalid option for %1: %2 = %3"), {filesystem.name, it.key(), it.value()}});
        }
    }
    return {};
}

ProcessRequest FilesystemCatalog::formatCommand(const Filesystem& filesystem, const QString& node, const QString& label,
                                                const OptionValues& options, int sectorSize, bool wholeDisk)
{
    ProcessRequest request{filesystem.program, filesystem.baseArguments};
    auto& arguments = request.arguments;
    if (wholeDisk) {
        arguments << filesystem.wholeDiskArguments;
    }
    if (!label.isEmpty()) {
        arguments << filesystem.labelOption << label;
    }
    for (const auto& option : filesystem.options) {
        const auto value = valueOf(option, options);
        if (option.arguments && value != option.defaultValue) {
            arguments << option.arguments(value, sectorSize);
        }
        // These values are written explicitly because the default of the program differs.
        if (option.id == "fat") {
            arguments << "-F" << value;
        } else if (option.id == "reserved") {
            arguments << "-m" << value;
        } else if (option.id == "quick" && value == "yes") {
            arguments << "--quick";
        }
    }
    arguments << node;
    // Slow when bad blocks are searched or when the volume is filled with zeros.
    request.timeout = std::chrono::milliseconds::zero();
    return request;
}

QString FilesystemCatalog::normalizeLabel(const Filesystem& filesystem, const QString& label)
{
    auto result = label.simplified();
    result.remove(forbiddenCharacters(filesystem));
    while (result.startsWith(u'-')) {
        result.remove(0, 1);
    }
    if (filesystem.uppercaseLabel) {
        result = result.toUpper();
    }
    while (labelSize(filesystem, result) > filesystem.labelLength) {
        result.chop(1);
    }
    return result.trimmed();
}

} // namespace usk

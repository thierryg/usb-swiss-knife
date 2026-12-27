/// @file main.cpp
/// Command line interface. Every function of the core is available to scripts.
#include "core/common/Units.h"
#include "core/devices/Inspector.h"
#include "core/forensics/ForensicEngine.h"
#include "core/media/AudioTypes.h"
#include "core/media/V4l2Camera.h"
#include "core/security/SecurityAudit.h"
#include "core/security/SupportBundle.h"
#include "core/storage/BlockInventory.h"
#include "core/storage/HelperClient.h"
#include "core/storage/ImageInspector.h"
#include "core/storage/Plan.h"
#include "core/storage/SafetyGuard.h"
#include "core/usb/UsbInventory.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTextStream>

#include <algorithm>
#include <functional>

#include <termios.h>
#include <unistd.h>

using namespace usk;

namespace {

QTextStream out(stdout);
QTextStream err(stderr);

int report(const Error& error)
{
    err << "Error: " << error.english() << Qt::endl;
    return 1;
}

void printJson(const QJsonValue& value)
{
    out << (value.isArray() ? QJsonDocument(value.toArray()) : QJsonDocument(value.toObject())).toJson();
}

QString speed(double bytesPerSecond)
{
    return formatSize(static_cast<quint64>(std::max(0.0, bytesPerSecond))) + "/s";
}

/// Reads a line without displaying it.
Secret askSecret(const QString& question)
{
    err << question << ": " << Qt::flush;
    termios previous{};
    const bool terminal = ::tcgetattr(STDIN_FILENO, &previous) == 0;
    if (terminal) {
        auto silent = previous;
        silent.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        ::tcsetattr(STDIN_FILENO, TCSAFLUSH, &silent);
    }
    QTextStream input(stdin);
    const Secret secret(input.readLine());
    if (terminal) {
        ::tcsetattr(STDIN_FILENO, TCSAFLUSH, &previous);
    }
    err << Qt::endl;
    return secret;
}

/// The commands, with access to the options.
class CommandLine
{
public:
    CommandLine() : m_blocks(m_runner) {}

    int run(const QStringList& arguments);

private:
    using Handler = int (CommandLine::*)();
    struct Command
    {
        const char* name;
        const char* arguments;
        const char* description;
        int minimum;
        Handler handler;
    };
    static const QList<Command>& commands();

    [[nodiscard]] QString argument(int index) const { return m_arguments.value(index); }
    [[nodiscard]] QString option(const char* name) const { return m_parser.value(name); }
    [[nodiscard]] bool has(const char* name) const { return m_parser.isSet(name); }
    [[nodiscard]] Result<Drive> findDrive(const QString& node) const;
    [[nodiscard]] Result<Secret> passphrase(bool isNew) const;
    [[nodiscard]] Result<PartitionSpec> partition() const;
    [[nodiscard]] Result<EncryptionOptions> encryption(const QString& name) const;
    int execute(const QString& node, StorageOperation operation);

    int tree();
    int list();
    int show();
    int drives();
    int filesystems();
    int inspect();
    int format();
    int layout();
    int addPartition();
    int formatPartition();
    int deletePartition();
    int write();
    int live();
    int erase();
    int wipeFree();
    int acquireDrive();
    int capacity();
    int benchmarkDrive();
    int unlock();
    int changeKey();
    int compare();
    int volumes();
    int carve();
    int deleted();
    int search();
    int analyze();
    int map();
    int cameras();
    int audio();
    int audit();
    int doctor();
    int bundle();

    SystemProcessRunner m_runner;
    SysfsUsbInventory m_usb;
    LsblkInventory m_blocks;
    QCommandLineParser m_parser;
    QStringList m_arguments;
};

const QList<CommandLine::Command>& CommandLine::commands()
{
    static const QList<Command> list{
        {"tree", "", "Show the devices in the order of the wiring", 0, &CommandLine::tree},
        {"list", "", "List the devices", 0, &CommandLine::list},
        {"show", "PORT", "Show every detail of a device, such as 3-2.1", 1, &CommandLine::show},
        {"drives", "", "List the USB drives", 0, &CommandLine::drives},
        {"filesystems", "", "List the file systems and their options", 0, &CommandLine::filesystems},
        {"inspect", "IMAGE", "Identify an ISO or a disk image", 1, &CommandLine::inspect},
        {"format", "DRIVE", "Erase a drive and create one partition", 1, &CommandLine::format},
        {"layout", "DRIVE", "Erase a drive and create several partitions (--part)", 1, &CommandLine::layout},
        {"add-partition", "DRIVE", "Create a partition in the free space", 1, &CommandLine::addPartition},
        {"format-partition", "DRIVE NUMBER", "Format a single partition", 2, &CommandLine::formatPartition},
        {"delete-partition", "DRIVE NUMBER", "Delete a partition", 2, &CommandLine::deletePartition},
        {"write", "IMAGE DRIVE", "Copy an image byte by byte and verify it", 2, &CommandLine::write},
        {"live", "ISO DRIVE", "Create a live drive with optional persistence", 2, &CommandLine::live},
        {"erase", "DRIVE", "Destroy the data beyond recovery (--profile)", 1, &CommandLine::erase},
        {"wipe-free", "DRIVE NUMBER", "Overwrite the free space of a partition", 2, &CommandLine::wipeFree},
        {"acquire", "DRIVE FILE", "Copy a drive to a file, with its checksums", 2, &CommandLine::acquireDrive},
        {"capacity", "DRIVE", "Detect a counterfeit drive (destroys the data)", 1, &CommandLine::capacity},
        {"benchmark", "DRIVE", "Measure the reading speed", 1, &CommandLine::benchmarkDrive},
        {"unlock", "DRIVE NUMBER TYPE", "Open a volume: luks2, veracrypt or bitlocker", 3, &CommandLine::unlock},
        {"passphrase", "DRIVE NUMBER ACTION", "LUKS passphrases: add, change or remove", 3, &CommandLine::changeKey},
        {"compare", "FILE FILE", "Compare two images", 2, &CommandLine::compare},
        {"volumes", "IMAGE", "Find the partitions of an image, even the deleted ones", 1, &CommandLine::volumes},
        {"carve", "IMAGE [DIRECTORY]", "Recover files from their content", 1, &CommandLine::carve},
        {"deleted", "IMAGE [DIRECTORY]", "Recover deleted files with their names", 1, &CommandLine::deleted},
        {"search", "IMAGE TEXT", "Search a text, or a preset: email, url, ipv4, iban, mac", 2, &CommandLine::search},
        {"analyze", "FILE", "Decode the structure and the metadata of a file", 1, &CommandLine::analyze},
        {"map", "IMAGE", "Measure the empty, random and readable areas", 1, &CommandLine::map},
        {"cameras", "", "List the cameras, their formats and resolutions", 0, &CommandLine::cameras},
        {"audio", "", "List the sound cards and their formats", 0, &CommandLine::audio},
        {"audit", "", "Search for problems and suspicious devices", 0, &CommandLine::audit},
        {"doctor", "", "Show the programs that are missing", 0, &CommandLine::doctor},
        {"report", "FILE", "Create a technical report without private data", 1, &CommandLine::bundle},
    };
    return list;
}

int CommandLine::run(const QStringList& arguments)
{
    QString help = "Toolbox for USB devices.\n\nCommands:\n";
    for (const auto& command : commands()) {
        help += QString("  %1 %2\n")
                    .arg(QString("%1 %2").arg(command.name, command.arguments), -38)
                    .arg(command.description);
    }
    m_parser.setApplicationDescription(help);
    m_parser.addHelpOption();
    m_parser.addVersionOption();
    m_parser.addPositionalArgument("command", "Command, see above.");
    m_parser.addOptions({
        {"json", "Print JSON."},
        {{"y", "yes"}, "Do not ask for a confirmation."},
        {"dry-run", "Show the steps without doing anything."},
        {"fs", "File system: see the command filesystems.", "name", "exfat"},
        {"label", "Name of the volume.", "text"},
        {"option", "Option of the file system, key=value. Can be repeated.", "option"},
        {"table", "Partition table: gpt, mbr or none.", "type", "gpt"},
        {"encrypt", "Encryption: luks2, luks1 or veracrypt.", "type"},
        {"cipher", "aes-xts-plain64, serpent-xts-plain64 or twofish-xts-plain64.", "name", "aes-xts-plain64"},
        {"recovery-key", "Also create a recovery key and print it once."},
        {"passphrase-file", "Read the passphrase from a file instead of the terminal.", "file"},
        {"new-passphrase-file", "Read the new passphrase from a file.", "file"},
        {"size", "Size of the partition, such as 4G. Default: all the space.", "size"},
        {"part", "Partition: SIZE,FS[,LABEL[,ENCRYPTION]]. SIZE can be \"rest\". Can be repeated.", "partition"},
        {"overwrite", "Overwrite before formatting: zero, random or discard.", "method"},
        {"sha256", "Expected checksum of the image.", "checksum"},
        {"no-verify", "Do not read the drive after writing."},
        {"persistence", "Size of the persistent partition.", "size"},
        {"data", "Use the rest of a live drive for files (exFAT)."},
        {"no-bios", "Do not install GRUB for BIOS computers."},
        {"profile", "Erasure: clear, random, dod, vsitr or maximum.", "name", "clear"},
        {"hardware", "First ask the drive to erase itself."},
        {"complete", "Test every block."},
        {"type", "Only recover these extensions, separated by commas.", "list"},
        {"regex", "The text to search is a regular expression."},
        {"with-private-data", "Keep the serial numbers in the report."},
    });
    m_parser.process(arguments);
    m_arguments = m_parser.positionalArguments();
    const auto name = m_arguments.isEmpty() ? QString() : m_arguments.takeFirst();
    for (const auto& command : commands()) {
        if (name == command.name) {
            if (m_arguments.size() < command.minimum) {
                err << "Usage: usb-swiss-knife-cli " << command.name << ' ' << command.arguments << Qt::endl;
                return 2;
            }
            return (this->*command.handler)();
        }
    }
    if (!name.isEmpty()) {
        err << "Unknown command: " << name << Qt::endl;
    }
    m_parser.showHelp(2);
}

Result<Drive> CommandLine::findDrive(const QString& node) const
{
    const auto drives = m_blocks.drives();
    if (!drives) {
        return std::unexpected(drives.error());
    }
    for (const auto& drive : *drives) {
        if (drive.disk.path == node) {
            return drive;
        }
    }
    return fail(ErrorCode::NotFound, {USK_TEXT("The drive %1 is not connected any more."), {node}});
}

Result<Secret> CommandLine::passphrase(bool isNew) const
{
    const auto file = option(isNew ? "new-passphrase-file" : "passphrase-file");
    if (!file.isEmpty()) {
        QFile input(file);
        if (!input.open(QIODevice::ReadOnly)) {
            return fail(ErrorCode::Io, {USK_TEXT("Cannot open the file %1."), {file}}, input.errorString());
        }
        auto line = input.readLine();
        while (line.endsWith('\n') || line.endsWith('\r')) {
            line.chop(1);
        }
        return Secret(line);
    }
    auto secret = askSecret(isNew ? "New passphrase" : "Passphrase");
    if ((isNew || has("encrypt") || has("part")) && !(askSecret("Again") == secret)) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("The two passphrases are different."));
    }
    return secret;
}

Result<EncryptionOptions> CommandLine::encryption(const QString& name) const
{
    using Kind = EncryptionOptions::Kind;
    static const QMap<QString, Kind> kinds{
        {"", Kind::None},       {"luks2", Kind::Luks2},         {"luks", Kind::Luks2},
        {"luks1", Kind::Luks1}, {"veracrypt", Kind::VeraCrypt}, {"bitlocker", Kind::BitLocker}};
    if (!kinds.contains(name)) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("Invalid encryption options."));
    }
    EncryptionOptions options;
    options.kind = kinds[name];
    options.cipher = option("cipher");
    if (options.isEnabled() && options.kind != Kind::BitLocker) {
        auto secret = passphrase(false);
        if (!secret) {
            return std::unexpected(secret.error());
        }
        options.passphrase = *secret;
        if (has("recovery-key")) {
            const auto key = generateRecoveryKey();
            out << "Recovery key (it is not stored anywhere): " << key << Qt::endl;
            options.recoveryKey = Secret(key);
        }
    }
    return options;
}

Result<PartitionSpec> CommandLine::partition() const
{
    PartitionSpec spec;
    spec.filesystem = option("fs");
    spec.label = option("label");
    if (has("size")) {
        const auto size = parseSize(option("size"));
        if (!size) {
            return fail(ErrorCode::InvalidArgument, USK_TEXT("The size is not valid."));
        }
        spec.size = *size;
    }
    for (const auto& item : m_parser.values("option")) {
        spec.options[item.section(u'=', 0, 0)] = item.section(u'=', 1);
    }
    const auto options = encryption(option("encrypt"));
    if (!options) {
        return std::unexpected(options.error());
    }
    spec.encryption = *options;
    return spec;
}

int CommandLine::execute(const QString& node, StorageOperation operation)
{
    const auto drive = findDrive(node);
    if (!drive) {
        return report(drive.error());
    }
    const StorageRequest request{drive->identity, std::move(operation)};
    const auto plan = buildPlan(request, *drive);
    if (!plan) {
        return report(plan.error());
    }
    if (request.isDestructive()) {
        if (const auto blockers = SafetyGuard::blockers(*drive); !blockers.isEmpty()) {
            return report({ErrorCode::Unsafe, blockers.first()});
        }
    }
    if (has("dry-run") || (request.isDestructive() && !has("yes"))) {
        out << drive->displayName() << ", " << formatSize(drive->disk.size) << ", " << node << "\n";
        for (int i = 0; i < plan->steps.size(); ++i) {
            const auto line = plan->steps[i].commandLine();
            out << QString("%1. %2").arg(i + 1, 3).arg(plan->steps[i].title.english()) << '\n';
            if (!line.isEmpty()) {
                out << "       " << line << '\n';
            }
        }
        out << Qt::flush;
        if (has("dry-run")) {
            return 0;
        }
        err << "The data can be LOST. Type " << node << " to continue: " << Qt::flush;
        QTextStream input(stdin);
        if (input.readLine().trimmed() != node) {
            err << "Cancelled." << Qt::endl;
            return 1;
        }
    }

    HelperClient client(m_runner);
    QEventLoop loop;
    int code = 1;
    QList<Message> steps;
    const bool terminal = ::isatty(STDERR_FILENO) != 0;
    QObject::connect(&client, &HelperClient::planned, [&](const auto& planned) { steps = planned; });
    QObject::connect(&client, &HelperClient::stepStarted, [&](int index) {
        err << (terminal ? "\r\x1b[K" : "") << QString("[%1/%2] ").arg(index + 1).arg(steps.size())
            << steps.value(index).english() << Qt::endl;
    });
    QObject::connect(&client, &HelperClient::progressed, [&](double fraction, double rate) {
        if (terminal) {
            err << QString("\r\x1b[K%1 %  %2").arg(100 * fraction, 5, 'f', 1).arg(rate > 0 ? speed(rate) : "")
                << Qt::flush;
        }
    });
    QObject::connect(&client, &HelperClient::logged,
                     [&](const Message& text) { err << "Note: " << text.english() << Qt::endl; });
    QObject::connect(&client, &HelperClient::succeeded, [&](const QJsonObject& data) {
        code = 0;
        err << (terminal ? "\r\x1b[K" : "") << "Done." << Qt::endl;
        if (!data.isEmpty()) {
            printJson(data);
        }
        loop.quit();
    });
    QObject::connect(&client, &HelperClient::failed, [&](const Error& error) {
        err << (terminal ? "\r\x1b[K" : "");
        code = report(error);
        loop.quit();
    });
    QMetaObject::invokeMethod(
        &client, [&] { client.start(request); }, Qt::QueuedConnection);
    loop.exec();
    return code;
}

int CommandLine::tree()
{
    out << formatTree(m_usb.devices());
    return 0;
}

int CommandLine::list()
{
    const auto devices = m_usb.devices();
    if (has("json")) {
        QJsonArray array;
        for (const auto& device : devices) {
            array << toJson(device);
        }
        printJson(array);
        return 0;
    }
    for (const auto& device : devices) {
        out << QString("%1 %2 %3 %4\n")
                   .arg(device.id, -10)
                   .arg(device.identifier())
                   .arg(kindName(device.kind), -20)
                   .arg(device.displayName());
    }
    return 0;
}

int CommandLine::show()
{
    const auto device = findDevice(m_usb.devices(), argument(0));
    if (!device) {
        return report({ErrorCode::NotFound, USK_TEXT("The device is not connected.")});
    }
    const auto details = InspectorRegistry::createDefault(m_runner).inspect(*device);
    if (has("json")) {
        printJson(toJson(details));
    } else {
        out << toPlainText(details);
    }
    return 0;
}

int CommandLine::drives()
{
    const auto drives = m_blocks.usbDrives();
    if (!drives) {
        return report(drives.error());
    }
    QJsonArray array;
    for (const auto& drive : *drives) {
        if (has("json")) {
            array << toJson(drive);
            continue;
        }
        out << drive.disk.path << "  " << drive.displayName() << "  " << formatSize(drive.disk.size) << "  port "
            << drive.identity.usbId << "  " << (drive.partitionTable.isEmpty() ? "-" : drive.partitionTable) << '\n';
        for (const auto& volume : drive.allVolumes()) {
            if (volume.type != "disk") {
                out << "  " << volume.path << "  " << formatSize(volume.size) << "  "
                    << (volume.filesystem.isEmpty() ? "-" : volume.filesystem) << "  " << volume.label << "  "
                    << volume.mountPoints.join(", ") << '\n';
            }
        }
    }
    if (has("json")) {
        printJson(array);
    }
    return 0;
}

int CommandLine::filesystems()
{
    for (const auto& filesystem : FilesystemCatalog::all()) {
        out << filesystem.id << ": " << filesystem.summary.english() << '\n';
        for (const auto& item : filesystem.options) {
            QStringList choices;
            for (const auto& choice : item.choices) {
                choices << choice.value;
            }
            const QString values = item.kind == FormatOption::Kind::Switch ? "yes, no"
                                   : item.kind == FormatOption::Kind::Number
                                       ? QString("%1 to %2").arg(item.minimum).arg(item.maximum)
                                   : item.kind == FormatOption::Kind::Hexadecimal ? "hexadecimal"
                                                                                  : choices.join(", ");
            out << QString("    %1 = %2   (%3; default: %4)\n")
                       .arg(item.id, values, item.title.english(), item.defaultValue);
        }
    }
    return 0;
}

int CommandLine::inspect()
{
    const auto info = inspectImage(argument(0));
    if (!info) {
        return report(info.error());
    }
    const auto yes = [](bool value) { return value ? "yes" : "no"; };
    out << "System:         " << info->familyName() << "\nVolume:         " << info->volumeLabel
        << "\nSize:           " << formatSize(info->fileSize) << "\nCompressed:     " << yes(info->compressed)
        << "\nByte copy:      " << yes(info->canCopyBytes()) << "\nFile copy:      " << yes(info->canExtract())
        << "\nUEFI:           " << yes(info->uefi) << "\nBIOS:           " << yes(info->legacyBoot)
        << "\nPersistence:    " << yes(info->supportsPersistence()) << '\n';
    return 0;
}

int CommandLine::format()
{
    static const QMap<QString, PartitionTable> tables{
        {"gpt", PartitionTable::Gpt}, {"mbr", PartitionTable::Mbr}, {"none", PartitionTable::None}};
    static const QMap<QString, EraseMethod> methods{{"", EraseMethod::Quick},
                                                    {"zero", EraseMethod::Zero},
                                                    {"random", EraseMethod::Random},
                                                    {"discard", EraseMethod::Discard}};
    if (!tables.contains(option("table")) || !methods.contains(option("overwrite"))) {
        return report({ErrorCode::InvalidArgument, USK_TEXT("The request is not valid.")});
    }
    const auto spec = partition();
    return spec ? execute(argument(0), LayoutRequest{tables[option("table")], methods[option("overwrite")], {*spec}})
                : report(spec.error());
}

int CommandLine::layout()
{
    LayoutRequest request;
    request.table = option("table") == "mbr" ? PartitionTable::Mbr : PartitionTable::Gpt;
    Secret shared;
    for (const auto& text : m_parser.values("part")) {
        const auto parts = text.split(u',');
        PartitionSpec spec;
        const auto size = parts[0] == "rest" ? std::optional<quint64>(0) : parseSize(parts[0]);
        if (!size || parts.size() < 2) {
            return report({ErrorCode::InvalidArgument, USK_TEXT("The size is not valid.")});
        }
        spec.size = *size;
        spec.filesystem = parts[1];
        spec.label = parts.value(2);
        const auto options = encryption(parts.value(3));
        if (!options) {
            return report(options.error());
        }
        spec.encryption = *options;
        request.partitions << spec;
    }
    return execute(argument(0), request);
}

int CommandLine::addPartition()
{
    const auto spec = partition();
    return spec ? execute(argument(0), AddPartitionRequest{*spec}) : report(spec.error());
}

int CommandLine::formatPartition()
{
    const auto spec = partition();
    return spec ? execute(argument(0), FormatPartitionRequest{argument(1).toInt(), *spec}) : report(spec.error());
}

int CommandLine::deletePartition()
{
    return execute(argument(0), DeletePartitionRequest{argument(1).toInt()});
}

int CommandLine::write()
{
    return execute(argument(1),
                   WriteImageRequest{QFileInfo(argument(0)).absoluteFilePath(), option("sha256"), !has("no-verify")});
}

int CommandLine::live()
{
    LiveUsbRequest request;
    request.image = QFileInfo(argument(0)).absoluteFilePath();
    request.sha256 = option("sha256");
    request.label = has("label") ? option("label") : request.label;
    request.legacyBoot = !has("no-bios");
    request.dataPartition = has("data");
    if (has("persistence")) {
        const auto size = parseSize(option("persistence"));
        const auto info = inspectImage(request.image);
        if (!size) {
            return report({ErrorCode::InvalidArgument, USK_TEXT("The size is not valid.")});
        }
        if (!info) {
            return report(info.error());
        }
        if (!info->supportsPersistence()) {
            return report({ErrorCode::InvalidArgument, USK_TEXT("This system does not support persistence.")});
        }
        const auto options = encryption(option("encrypt"));
        if (!options) {
            return report(options.error());
        }
        request.persistenceSize = *size;
        request.persistenceLabel = info->persistenceLabel();
        request.persistenceEncryption = *options;
    }
    return execute(argument(1), request);
}

int CommandLine::erase()
{
    static const QMap<QString, EraseProfile> profiles{{"clear", EraseProfile::Clear},
                                                      {"random", EraseProfile::Random},
                                                      {"dod", EraseProfile::Dod},
                                                      {"vsitr", EraseProfile::Vsitr},
                                                      {"maximum", EraseProfile::Maximum}};
    if (!profiles.contains(option("profile"))) {
        return report({ErrorCode::InvalidArgument, USK_TEXT("The request is not valid.")});
    }
    return execute(argument(0), EraseRequest{profiles[option("profile")], !has("no-verify"), has("hardware")});
}

int CommandLine::wipeFree()
{
    return execute(argument(0), WipeFreeSpaceRequest{argument(1).toInt()});
}

int CommandLine::acquireDrive()
{
    return execute(argument(0), AcquireRequest{QFileInfo(argument(1)).absoluteFilePath()});
}

int CommandLine::capacity()
{
    return execute(argument(0), CapacityTestRequest{has("complete")});
}

int CommandLine::benchmarkDrive()
{
    return execute(argument(0), BenchmarkRequest{});
}

int CommandLine::unlock()
{
    const auto secret = passphrase(false);
    if (!secret) {
        return report(secret.error());
    }
    const auto type = argument(2);
    const auto kind = type == "veracrypt"   ? EncryptionOptions::Kind::VeraCrypt
                      : type == "bitlocker" ? EncryptionOptions::Kind::BitLocker
                                            : EncryptionOptions::Kind::Luks2;
    return execute(argument(0), UnlockRequest{argument(1).toInt(), kind, *secret});
}

int CommandLine::changeKey()
{
    using Action = LuksKeyRequest::Action;
    static const QMap<QString, Action> actions{
        {"add", Action::Add}, {"change", Action::Change}, {"remove", Action::Remove}};
    if (!actions.contains(argument(2))) {
        return report({ErrorCode::InvalidArgument, USK_TEXT("The request is not valid.")});
    }
    LuksKeyRequest request{argument(1).toInt(), actions[argument(2)]};
    const auto current = passphrase(false);
    if (!current) {
        return report(current.error());
    }
    request.passphrase = *current;
    if (request.action != Action::Remove) {
        const auto fresh = passphrase(true);
        if (!fresh) {
            return report(fresh.error());
        }
        request.newPassphrase = *fresh;
    }
    return execute(argument(0), request);
}

int CommandLine::compare()
{
    const auto result = compareFiles(argument(0), argument(1), {});
    if (!result) {
        return report(result.error());
    }
    if (result->identical) {
        out << "Identical\n";
        return 0;
    }
    out << "Different: " << result->differentBlocks << " blocks of 4 KiB, first difference at "
        << result->firstDifference << "\nSizes: " << result->leftSize << " and " << result->rightSize << '\n';
    return 1;
}

int CommandLine::volumes()
{
    const auto source = FileSource::open(argument(0));
    if (!source) {
        return report(source.error());
    }
    for (const auto& volume : findVolumes(**source)) {
        out << QString("%1 %2 %3 %4 %5\n")
                   .arg(volume.offset, 14)
                   .arg(formatSize(volume.size), 10)
                   .arg(volume.filesystem.isEmpty() ? "?" : volume.filesystem, -12)
                   .arg(volume.lost ? "LOST" : "listed", -7)
                   .arg(volume.label);
    }
    return 0;
}

int CommandLine::carve()
{
    const auto source = FileSource::open(argument(0));
    if (!source) {
        return report(source.error());
    }
    CarveOptions options;
    options.extensions = option("type").split(u',', Qt::SkipEmptyParts);
    options.outputDirectory = argument(1).isEmpty() ? QString() : QFileInfo(argument(1)).absoluteFilePath();
    const auto files = carveFiles(**source, options, {}, [this](const CarvedFile& file) {
        if (!has("json")) {
            out << QString("%1 %2 %3%4\n")
                       .arg(file.offset, 14)
                       .arg(file.size, 12)
                       .arg(file.format)
                       .arg(file.duplicate  ? "  (duplicate)"
                            : file.complete ? ""
                                            : "  (incomplete)")
                << Qt::flush;
        }
    });
    if (!files) {
        return report(files.error());
    }
    if (has("json")) {
        QJsonArray array;
        for (const auto& file : *files) {
            array << QJsonObject{{"offset", QString::number(file.offset)},
                                 {"size", QString::number(file.size)},
                                 {"format", file.format},
                                 {"complete", file.complete},
                                 {"path", file.path},
                                 {"sha256", file.sha256},
                                 {"duplicate", file.duplicate}};
        }
        printJson(array);
    } else {
        out << files->size() << " files\n";
    }
    return 0;
}

int CommandLine::deleted()
{
    const auto source = FileSource::open(argument(0));
    if (!source) {
        return report(source.error());
    }
    const DeletedFileFinder finder(m_runner);
    for (const auto& volume : findVolumes(**source)) {
        const auto files = finder.list(argument(0), volume);
        if (!files) {
            err << "Volume at " << volume.offset << ": " << files.error().english() << Qt::endl;
            continue;
        }
        for (const auto& file : *files) {
            out << file.inode << '\t' << file.path << (file.reallocated ? "  (overwritten)" : "") << '\n';
            if (!argument(1).isEmpty() && !file.isDirectory) {
                const auto path = finder.recover(argument(0), file, QFileInfo(argument(1)).absoluteFilePath());
                out << "    " << (path ? *path : path.error().english()) << '\n';
            }
        }
    }
    return 0;
}

int CommandLine::search()
{
    const auto source = FileSource::open(argument(0));
    if (!source) {
        return report(source.error());
    }
    SearchOptions options{argument(1), has("regex")};
    if (searchPresets().contains(options.pattern)) {
        options.pattern = searchPresets()[options.pattern];
        options.regularExpression = true;
    }
    const auto matches = searchText(**source, options, {});
    if (!matches) {
        return report(matches.error());
    }
    for (const auto& match : *matches) {
        out << QString("%1 %2 %3\n").arg(match.offset, 14).arg(match.utf16 ? "UTF-16" : "UTF-8 ").arg(match.text);
    }
    return matches->isEmpty() ? 1 : 0;
}

int CommandLine::analyze()
{
    const auto source = FileSource::open(argument(0));
    if (!source) {
        return report(source.error());
    }
    const auto file = FormatRegistry::instance().parse(**source);
    if (!file) {
        out << hexDump(**source, 0, 256);
        return report({ErrorCode::Format, USK_TEXT("The format is not recognized.")});
    }
    if (has("json")) {
        printJson(file->root.toJson());
        return 0;
    }
    const std::function<void(const Field&, int)> print = [&print](const Field& field, int depth) {
        out << QString("%1 %2 ").arg(field.offset, 10, 16, QChar('0')).arg(field.size, 10) << QString(depth * 2, ' ')
            << field.name << (field.value.isEmpty() ? "" : ": ") << field.value << '\n';
        for (const auto& child : field.children) {
            print(child, depth + 1);
        }
    };
    print(file->root, 0);
    return 0;
}

int CommandLine::map()
{
    const auto source = FileSource::open(argument(0));
    if (!source) {
        return report(source.error());
    }
    const auto content = mapContent(**source, 64, {});
    if (!content) {
        return report(content.error());
    }
    static const QString levels = QString::fromUtf8(" ▁▂▃▄▅▆▇█");
    for (const float value : content->entropy) {
        out << levels[std::clamp(static_cast<int>(value + 0.5F), 0, 8)];
    }
    out << QString("\nEmpty: %1 %   Random or encrypted: %2 %   Readable: %3 %\n")
               .arg(100 * content->empty, 0, 'f', 2)
               .arg(100 * content->random, 0, 'f', 2)
               .arg(100 * content->data, 0, 'f', 2);
    out << (content->looksErased() ? "No readable data was found.\n" : "Readable data is present.\n");
    return 0;
}

int CommandLine::cameras()
{
    for (const auto& camera : V4l2Provider().cameras()) {
        out << camera.node << "  " << camera.name << "  (" << camera.driver << ", " << camera.bus << ")\n";
        for (const auto& format : camera.formats) {
            out << "  " << format.code() << "  " << format.description << '\n';
            for (const auto& size : format.sizes) {
                QStringList rates;
                for (const double rate : size.rates) {
                    rates << QString::number(rate, 'g', 4);
                }
                out << "    " << size.text() << "  " << rates.join(", ") << " fps\n";
            }
        }
    }
    return 0;
}

int CommandLine::audio()
{
    for (const auto& card : AudioInventory().cards()) {
        out << card.index << "  " << card.name << "  (" << card.device()
            << (card.usbId.isEmpty() ? "" : ", USB port " + card.usbId) << ")\n";
        const auto print = [](const char* title, const QList<AudioMode>& modes) {
            for (const auto& mode : modes) {
                QStringList rates;
                for (const int rate : mode.rates) {
                    rates << QString::number(rate);
                }
                out << "  " << title << "  " << mode.format << "  " << mode.channels << " ch  " << rates.join(", ")
                    << " Hz\n";
            }
        };
        print("Playback", card.playback);
        print("Capture ", card.capture);
    }
    return 0;
}

int CommandLine::audit()
{
    const auto devices = m_usb.devices();
    const auto findings = diagnoseTopology(devices) + auditDevices(devices) + auditUdevRules();
    if (has("json")) {
        QJsonArray array;
        for (const auto& finding : findings) {
            array << toJson(finding);
        }
        printJson(array);
    } else {
        for (const auto& finding : findings) {
            const auto device = findDevice(devices, finding.deviceId);
            out << '[' << severityId(finding.severity) << "] "
                << (device ? device->id + " " + device->displayName() + ": " : QString()) << finding.message.english()
                << "\n    " << finding.advice.english() << '\n';
        }
        out << findings.size() << " findings\n";
    }
    return std::ranges::any_of(findings, [](const Finding& f) { return f.severity == Severity::Critical; }) ? 3 : 0;
}

int CommandLine::doctor()
{
    for (const auto& item : checkDependencies(m_runner)) {
        out << QString("%1 %2 %3\n")
                   .arg(item.path.isEmpty() ? "missing" : "ok", -8)
                   .arg(item.program, -16)
                   .arg(item.purpose.english());
    }
    return 0;
}

int CommandLine::bundle()
{
    SupportData data;
    data.devices = m_usb.devices();
    data.drives = m_blocks.usbDrives().value_or(QList<Drive>());
    data.findings = diagnoseTopology(data.devices) + auditDevices(data.devices) + auditUdevRules();
    data.dependencies = checkDependencies(m_runner);
    data.kernelLog = readKernelLog(m_runner);
    const auto status = writePrivateFile(argument(0), createSupportBundle(data, !has("with-private-data")));
    return status ? 0 : report(status.error());
}

} // namespace

int main(int argc, char* argv[])
{
    const QCoreApplication application(argc, argv);
    QCoreApplication::setApplicationName("usb-swiss-knife-cli");
    QCoreApplication::setApplicationVersion(USK_VERSION);
    return CommandLine().run(QCoreApplication::arguments());
}

#include "core/storage/Plan.h"

#include "core/common/Units.h"

#include <algorithm>

namespace usk {
namespace {

constexpr auto LUKS_GPT_TYPE = "CA7D7CCB-63ED-4C53-861C-1742536059CC";
constexpr auto LINUX_GPT_TYPE = "0FC63DAF-8483-4772-8E79-3D69D8477DE4";
constexpr quint64 ALIGNMENT = 1 * MiB;

/// Accumulates the steps of one request.
class PlanBuilder
{
public:
    explicit PlanBuilder(const Drive& drive) : m_drive(drive) {}

    Status operator()(const LayoutRequest& request);
    Status operator()(const FormatPartitionRequest& request);
    Status operator()(const AddPartitionRequest& request);
    Status operator()(const DeletePartitionRequest& request);
    Status operator()(const EraseRequest& request);
    Status operator()(const WriteImageRequest& request);
    Status operator()(const LiveUsbRequest& request);
    Status operator()(const AcquireRequest& request);
    Status operator()(const CapacityTestRequest& request);
    Status operator()(const BenchmarkRequest& request);
    Status operator()(const LuksKeyRequest& request);
    Status operator()(const WipeFreeSpaceRequest& request);
    Status operator()(const UnlockRequest& request);

    [[nodiscard]] Plan take() { return std::move(m_plan); }

private:
    [[nodiscard]] const QString& disk() const { return m_drive.disk.path; }

    void add(Message title, StepAction action, double weight = 1)
    {
        m_plan.steps << Step{std::move(title), std::move(action), weight};
    }
    void command(Message title, QString program, QStringList arguments, QByteArray input = {}, double weight = 1)
    {
        CommandStep step{{std::move(program), std::move(arguments), std::move(input)}};
        step.request.timeout = std::chrono::minutes(10);
        add(std::move(title), std::move(step), weight);
    }
    void release() { add(USK_TEXT("Release the drive"), ReleaseStep{}); }
    void flush() { add(USK_TEXT("Write the remaining data"), FlushStep{}, 2); }
    void removeSignatures();
    void erase(EraseMethod method);
    void createTable(PartitionTable table, const QList<PartitionSpec>& partitions);
    void populate(const PartitionSpec& spec, const QString& node, bool wholeDisk = false);
    /// Adds the step that opens an encrypted volume. Returns the path of the opened volume.
    QString openVolume(EncryptionOptions::Kind kind, const QString& node, const Secret& passphrase);
    void destroyKeys();
    [[nodiscard]] Result<Volume> target(int number) const;
    [[nodiscard]] Status checkSpace(const QList<PartitionSpec>& partitions) const;
    [[nodiscard]] Result<Volume> partition(int number) const;

    const Drive& m_drive;
    Plan m_plan;
};

/// Line of the script of sfdisk that creates a partition.
QString partitionLine(const PartitionSpec& spec, bool gpt)
{
    const auto* filesystem = FilesystemCatalog::find(spec.filesystem);
    QString type = filesystem == nullptr ? (gpt ? LINUX_GPT_TYPE : "83")
                   : gpt                 ? filesystem->gptType
                                         : filesystem->mbrType;
    if (spec.encryption.kind == EncryptionOptions::Kind::VeraCrypt) {
        type = gpt ? "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7" : "07"; // Visible in Windows.
    } else if (spec.encryption.isEnabled()) {
        type = gpt ? LUKS_GPT_TYPE : "e8";
    }
    QString line;
    if (spec.size != 0) {
        line += QString("size=%1MiB, ").arg(spec.size / MiB);
    }
    line += "type=" + type;
    if (spec.bootable) {
        line += gpt ? ", attrs=\"LegacyBIOSBootable\"" : ", bootable";
    }
    return line + '\n';
}

void PlanBuilder::removeSignatures()
{
    QStringList nodes;
    for (const auto& volume : m_drive.disk.children) {
        if (volume.type == "part") {
            nodes << volume.path;
        }
    }
    // The partitions first: their nodes disappear with the partition table.
    nodes << disk();
    command(USK_TEXT("Remove the previous signatures"), "wipefs", QStringList{"--all", "--force"} + nodes);
}

void PlanBuilder::erase(EraseMethod method)
{
    switch (method) {
    case EraseMethod::Quick:
        break;
    case EraseMethod::Zero:
        add(USK_TEXT("Overwrite the drive with zeros"), FillStep{}, 100);
        break;
    case EraseMethod::Random:
        add(USK_TEXT("Overwrite the drive with random data"), FillStep{{true, 0}}, 100);
        break;
    case EraseMethod::Discard:
        command(USK_TEXT("Tell the drive to discard its blocks"), "blkdiscard", {"--force", disk()}, {}, 3);
        break;
    }
}

void PlanBuilder::createTable(PartitionTable table, const QList<PartitionSpec>& partitions)
{
    const bool gpt = table == PartitionTable::Gpt;
    QString script = QString("label: %1\n").arg(gpt ? "gpt" : "dos");
    QStringList nodes;
    for (const auto& partition : partitions) {
        script += partitionLine(partition, gpt);
        nodes << partitionPath(disk(), static_cast<int>(nodes.size()) + 1);
    }
    command(USK_TEXT("Create the partition table"), "sfdisk",
            {"--quiet", "--wipe", "always", "--wipe-partitions", "always", disk()}, script.toUtf8(), 2);
    add(USK_TEXT("Wait for the new partitions"), WaitForNodesStep{nodes});
}

QString PlanBuilder::openVolume(EncryptionOptions::Kind kind, const QString& node, const Secret& passphrase)
{
    using Kind = EncryptionOptions::Kind;
    const QString mapping = "usk-" + node.section(u'/', -1);
    CommandStep open{{"cryptsetup", {"open"}}, passphrase};
    auto& arguments = open.request.arguments;
    if (kind == Kind::VeraCrypt) {
        // For this type, --key-file has another meaning: the passphrase is the first line.
        arguments << "--type"
                  << "tcrypt"
                  << "--veracrypt";
    } else if (kind == Kind::BitLocker) {
        arguments << "--type"
                  << "bitlk"
                  << "--key-file"
                  << "-";
    } else {
        arguments << "--key-file"
                  << "-";
    }
    arguments << node << mapping;
    open.request.timeout = std::chrono::minutes(5);
    add(USK_TEXT("Open the encrypted volume"), open, 3);
    return "/dev/mapper/" + mapping;
}

void PlanBuilder::populate(const PartitionSpec& spec, const QString& node, bool wholeDisk)
{
    using Kind = EncryptionOptions::Kind;
    const auto& encryption = spec.encryption;
    const auto* filesystem = FilesystemCatalog::find(spec.filesystem);
    QString target = node;

    if (encryption.kind == Kind::VeraCrypt) {
        add({USK_TEXT("Encrypt %1 with %2"), {node, "VeraCrypt"}}, VeraCryptStep{node, encryption.passphrase}, 6);
        if (filesystem == nullptr) {
            return;
        }
        target = openVolume(Kind::VeraCrypt, node, encryption.passphrase);
        m_plan.mappings << target.section(u'/', -1);
    } else if (encryption.isEnabled()) {
        const bool luks2 = encryption.kind == Kind::Luks2;
        CommandStep format{{"cryptsetup",
                            {"luksFormat", "--batch-mode", "--type", luks2 ? "luks2" : "luks1", "--cipher",
                             encryption.cipher, "--key-size", QString::number(encryption.keyBits), "--hash", "sha256",
                             "--iter-time", QString::number(encryption.iterationMs)}},
                           encryption.passphrase};
        if (luks2) {
            format.request.arguments << "--pbkdf" << encryption.derivation;
        }
        format.request.arguments << "--key-file"
                                 << "-" << node;
        format.request.timeout = std::chrono::minutes(5);
        add({USK_TEXT("Encrypt %1 with %2"), {node, luks2 ? "LUKS2" : "LUKS1"}}, format, 6);
        if (!encryption.recoveryKey.isEmpty()) {
            CommandStep key{{"cryptsetup", {"luksAddKey", "--batch-mode", "--key-file", "-", node, "{key}"}},
                            encryption.passphrase,
                            encryption.recoveryKey};
            key.request.timeout = std::chrono::minutes(5);
            add(USK_TEXT("Add the recovery key"), key, 4);
        }
        if (filesystem == nullptr) {
            return;
        }
        target = openVolume(encryption.kind, node, encryption.passphrase);
        m_plan.mappings << target.section(u'/', -1);
    }
    if (filesystem == nullptr) {
        return;
    }
    add({USK_TEXT("Create the file system %1 on %2"), {filesystem->name, node}},
        CommandStep{FilesystemCatalog::formatCommand(*filesystem, target, spec.label, spec.options,
                                                     m_drive.logicalSectorSize, wholeDisk)},
        6);
    if (filesystem->posixOwner) {
        add(USK_TEXT("Give the new volume to the user"), PrepareRootStep{target});
    }
    if (target != node) {
        command(USK_TEXT("Close the encrypted volume"), "cryptsetup", {"close", m_plan.mappings.last()});
    }
}

Status PlanBuilder::checkSpace(const QList<PartitionSpec>& partitions) const
{
    quint64 total = 2 * ALIGNMENT; // The table at the start, and the copy of GPT at the end.
    for (const auto& partition : partitions) {
        total += std::max<quint64>(partition.size, ALIGNMENT);
    }
    if (total > m_drive.disk.size) {
        return fail(ErrorCode::InvalidArgument, {USK_TEXT("The partitions need %1, and the drive has %2."),
                                                 {formatSize(total), formatSize(m_drive.disk.size)}});
    }
    return {};
}

Result<Volume> PlanBuilder::partition(int number) const
{
    const auto& children = m_drive.disk.children;
    const auto found = std::ranges::find(children, number, &Volume::number);
    if (found == children.end()) {
        return fail(ErrorCode::NotFound, {USK_TEXT("The partition %1 does not exist."), {QString::number(number)}});
    }
    return *found;
}

Status PlanBuilder::operator()(const LayoutRequest& request)
{
    USK_TRY(checkSpace(request.partitions));
    if (request.table == PartitionTable::Mbr && m_drive.disk.size > 2048 * GiB) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("An MBR table is limited to 2 TB. Choose GPT."));
    }
    release();
    removeSignatures();
    erase(request.erase);
    if (request.table == PartitionTable::None) {
        populate(request.partitions.first(), disk(), true);
    } else {
        createTable(request.table, request.partitions);
        for (int i = 0; i < request.partitions.size(); ++i) {
            populate(request.partitions[i], partitionPath(disk(), i + 1));
        }
    }
    flush();
    return {};
}

Status PlanBuilder::operator()(const FormatPartitionRequest& request)
{
    const auto target = partition(request.number);
    USK_TRY(target);
    const auto& spec = request.specification;
    if (const auto* filesystem = FilesystemCatalog::find(spec.filesystem)) {
        USK_TRY(FilesystemCatalog::validate(*filesystem, spec.label, spec.options, target->size));
    }
    release();
    command(USK_TEXT("Remove the previous signatures"), "wipefs", {"--all", "--force", target->path});
    // The type of the partition must match its new content, otherwise Windows ignores it.
    const bool gpt = m_drive.partitionTable == "gpt";
    const auto line = partitionLine({0, spec.filesystem, {}, {}, false, spec.encryption}, gpt);
    command(USK_TEXT("Set the type of the partition"), "sfdisk",
            {"--quiet", "--part-type", disk(), QString::number(request.number), line.section(u'=', 1).trimmed()});
    add(USK_TEXT("Wait for the new partitions"), WaitForNodesStep{{target->path}});
    populate(spec, target->path);
    flush();
    return {};
}

Status PlanBuilder::operator()(const AddPartitionRequest& request)
{
    if (m_drive.partitionTable.isEmpty()) {
        return fail(ErrorCode::Conflict, USK_TEXT("The drive has no partition table. Create one first."));
    }
    const bool gpt = m_drive.partitionTable == "gpt";
    // sfdisk gives the first free number.
    int number = 1;
    while (partition(number)) {
        ++number;
    }
    if (!gpt && number > 4) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("An MBR table is limited to 4 partitions. Choose GPT."));
    }
    const auto node = partitionPath(disk(), number);
    release();
    command(USK_TEXT("Add the partition"), "sfdisk", {"--quiet", "--append", "--wipe-partitions", "always", disk()},
            partitionLine(request.specification, gpt).toUtf8(), 2);
    add(USK_TEXT("Wait for the new partitions"), WaitForNodesStep{{node}});
    populate(request.specification, node);
    flush();
    return {};
}

Status PlanBuilder::operator()(const DeletePartitionRequest& request)
{
    const auto target = partition(request.number);
    USK_TRY(target);
    release();
    command(USK_TEXT("Remove the previous signatures"), "wipefs", {"--all", "--force", target->path});
    command(USK_TEXT("Delete the partition"), "sfdisk",
            {"--quiet", "--delete", disk(), QString::number(request.number)});
    flush();
    return {};
}

void PlanBuilder::destroyKeys()
{
    // Without its keys, an encrypted volume is lost at once, even in the spare blocks that no
    // program can overwrite.
    for (const auto& volume : m_drive.allVolumes()) {
        if (volume.filesystem == "crypto_LUKS") {
            command({USK_TEXT("Destroy the encryption keys of %1"), {volume.path}}, "cryptsetup",
                    {"luksErase", "--batch-mode", volume.path});
        }
    }
}

Status PlanBuilder::operator()(const EraseRequest& request)
{
    release();
    destroyKeys();
    removeSignatures();
    if (request.hardware) {
        add(USK_TEXT("Ask the drive to erase itself"), HardwareEraseStep{}, 20);
    }
    const auto passes = passesOf(request.profile);
    for (qsizetype i = 0; i < passes.size(); ++i) {
        const bool verify = request.verify && i + 1 == passes.size();
        add({verify ? USK_TEXT("Overwrite the drive and verify it (pass %1 of %2)")
                    : USK_TEXT("Overwrite the drive (pass %1 of %2)"),
             {QString::number(i + 1), QString::number(passes.size())}},
            FillStep{passes[i], verify}, verify ? 180 : 100);
    }
    flush();
    static const QMap<EraseProfile, QString> names{{EraseProfile::Clear, "NIST SP 800-88 Clear"},
                                                   {EraseProfile::Random, "Random data"},
                                                   {EraseProfile::Dod, "DoD 5220.22-M (3 passes)"},
                                                   {EraseProfile::Vsitr, "VSITR (7 passes)"},
                                                   {EraseProfile::Maximum, "Maximum (2 random passes, zeros)"}};
    add(USK_TEXT("Create the certificate of erasure"),
        CertificateStep{names.value(request.profile), static_cast<int>(passes.size()), request.verify});
    return {};
}

Result<Volume> PlanBuilder::target(int number) const
{
    return number == 0 ? Result<Volume>(m_drive.disk) : partition(number);
}

Status PlanBuilder::operator()(const WipeFreeSpaceRequest& request)
{
    const auto volume = target(request.number);
    USK_TRY(volume);
    if (FilesystemCatalog::find(volume->filesystem) == nullptr) {
        return fail(ErrorCode::Conflict, {USK_TEXT("%1 has no file system that can be opened."), {volume->path}});
    }
    release();
    add(USK_TEXT("Overwrite the free space"), WipeFreeSpaceStep{volume->path, volume->filesystem}, 100);
    flush();
    return {};
}

Status PlanBuilder::operator()(const UnlockRequest& request)
{
    const auto volume = target(request.number);
    USK_TRY(volume);
    if (!volume->children.isEmpty()) {
        return fail(ErrorCode::Conflict, {USK_TEXT("%1 is already open."), {volume->path}});
    }
    openVolume(request.kind, volume->path, request.passphrase);
    return {};
}

Status PlanBuilder::operator()(const WriteImageRequest& request)
{
    if (!request.sha256.isEmpty()) {
        add(USK_TEXT("Verify the checksum of the image"), ChecksumStep{request.image, request.sha256}, 10);
    }
    release();
    removeSignatures();
    add(request.verify ? USK_TEXT("Write the image and verify it") : USK_TEXT("Write the image"),
        WriteImageStep{request.image, request.verify}, 100);
    flush();
    return {};
}

Status PlanBuilder::operator()(const LiveUsbRequest& request)
{
    // [ FAT32 system ][ ext4 persistence, optional ][ exFAT files, optional ]
    const bool persistent = request.persistenceSize != 0;
    PartitionSpec system{0, "vfat", request.label, {}, true, {}};
    QList<PartitionSpec> partitions;
    if (persistent || request.dataPartition) {
        // The size of the image is only known by the executor, which opens it as the user. 8 GiB
        // is enough for every live system, and a smaller drive is shared proportionally.
        const quint64 available = m_drive.disk.size - std::min(m_drive.disk.size, 4 * ALIGNMENT);
        const quint64 minimum = 512 * MiB + request.persistenceSize;
        if (available < minimum) {
            return fail(ErrorCode::InvalidArgument, USK_TEXT("The drive is too small for the persistent partition."));
        }
        const quint64 rest = available - request.persistenceSize;
        system.size = request.dataPartition ? std::min<quint64>(8 * GiB, rest / 2) : rest;
        system.size -= system.size % MiB;
    }
    partitions << system;
    if (persistent) {
        PartitionSpec storage{request.persistenceSize,      "ext4", request.persistenceLabel, {}, false,
                              request.persistenceEncryption};
        partitions << storage;
    }
    if (request.dataPartition) {
        partitions << PartitionSpec{0, "exfat", "DATA"};
    }
    USK_TRY(checkSpace(partitions));

    if (!request.sha256.isEmpty()) {
        add(USK_TEXT("Verify the checksum of the image"), ChecksumStep{request.image, request.sha256}, 10);
    }
    add(USK_TEXT("Verify that the files of the image fit on the drive"),
        CheckFilesStep{request.image, system.size != 0 ? system.size : m_drive.disk.size - 2 * ALIGNMENT});
    release();
    removeSignatures();
    createTable(PartitionTable::Mbr, partitions);
    populate(system, partitionPath(disk(), 1));
    if (persistent) {
        populate(partitions[1], partitionPath(disk(), 2));
        // Debian Live reads this file; Ubuntu ignores it.
        for (auto& step : m_plan.steps) {
            if (auto* prepare = std::get_if<PrepareRootStep>(&step.action)) {
                prepare->giveToUser = false;
                prepare->fileName = "persistence.conf";
                prepare->content = "/ union\n";
                step.title = USK_TEXT("Prepare the persistent volume");
            }
        }
    }
    if (request.dataPartition) {
        populate(partitions.last(), partitionPath(disk(), static_cast<int>(partitions.size())));
    }
    add(USK_TEXT("Copy the files of the system"),
        ExtractIsoStep{request.image, partitionPath(disk(), 1), request.label, request.legacyBoot, persistent,
                       request.persistenceEncryption.isEnabled()},
        100);
    flush();
    return {};
}

Status PlanBuilder::operator()(const AcquireRequest& request)
{
    add(USK_TEXT("Copy the drive to a file"), AcquireStep{request.output}, 100);
    return {};
}

Status PlanBuilder::operator()(const CapacityTestRequest& request)
{
    release();
    removeSignatures();
    add(USK_TEXT("Test the real capacity"), CapacityTestStep{request.complete}, 100);
    flush();
    return {};
}

Status PlanBuilder::operator()(const BenchmarkRequest&)
{
    add(USK_TEXT("Measure the reading speed"), BenchmarkStep{}, 100);
    return {};
}

Status PlanBuilder::operator()(const LuksKeyRequest& request)
{
    const auto volume = target(request.number);
    USK_TRY(volume);
    const auto node = volume->path;
    if (volume->filesystem != "crypto_LUKS") {
        return fail(ErrorCode::Conflict, {USK_TEXT("%1 is not encrypted with LUKS."), {node}});
    }
    CommandStep step{{"cryptsetup", {}}, request.passphrase, request.newPassphrase};
    step.request.timeout = std::chrono::minutes(5);
    switch (request.action) {
    case LuksKeyRequest::Action::Add:
        step.request.arguments = {"luksAddKey", "--batch-mode", "--key-file", "-", node, "{key}"};
        add(USK_TEXT("Add a passphrase"), step);
        break;
    case LuksKeyRequest::Action::Change:
        step.request.arguments = {"luksChangeKey", "--batch-mode", "--key-file", "-", node, "{key}"};
        add(USK_TEXT("Change the passphrase"), step);
        break;
    case LuksKeyRequest::Action::Remove:
        // cryptsetup removes the last key without a question when its input is not a terminal.
        add(USK_TEXT("Verify that another passphrase exists"), KeepOneKeyStep{node});
        step.newKey = {};
        step.request.arguments = {"luksRemoveKey", "--batch-mode", "--key-file", "-", node};
        add(USK_TEXT("Remove the passphrase"), step);
        break;
    }
    return {};
}

} // namespace

QString Step::commandLine() const
{
    const auto* command = std::get_if<CommandStep>(&action);
    if (command == nullptr) {
        return {};
    }
    QString line = command->request.program;
    for (const auto& argument : command->request.arguments) {
        line += ' ' + (argument.isEmpty() || argument.contains(u' ') ? '\'' + argument + '\'' : argument);
    }
    return line;
}

Result<Plan> buildPlan(const StorageRequest& request, const Drive& drive)
{
    USK_TRY(request.validate());
    PlanBuilder builder(drive);
    USK_TRY(std::visit(builder, request.operation));
    return builder.take();
}

QStringList requiredPrograms(const Plan& plan)
{
    QStringList programs;
    for (const auto& step : plan.steps) {
        if (const auto* command = std::get_if<CommandStep>(&step.action);
            command != nullptr && !programs.contains(command->request.program)) {
            programs << command->request.program;
        }
    }
    return programs;
}

} // namespace usk

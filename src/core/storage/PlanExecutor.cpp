#include "core/storage/PlanExecutor.h"

#include "core/storage/ImageInspector.h"
#include "core/storage/IsoExtractor.h"
#include "core/storage/SafetyGuard.h"
#include "core/storage/VeraCryptFormat.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QThread>

#include <algorithm>
#include <functional>

#include <fcntl.h>
#include <unistd.h>

namespace usk {

PlanExecutor::PlanExecutor(const IProcessRunner& runner, const IBlockInventory& inventory, ISystemPort& system,
                           IOperationObserver& observer)
    : m_runner(runner), m_inventory(inventory), m_system(system), m_observer(observer)
{
}

Result<Drive> PlanExecutor::verifyDrive() const
{
    const auto drives = m_inventory.drives();
    if (!drives) {
        return std::unexpected(drives.error());
    }
    return SafetyGuard::locate(*drives, m_request.device, m_request.isDestructive());
}

Status PlanExecutor::checkPrograms(const Plan& plan) const
{
    for (const auto& program : requiredPrograms(plan)) {
        if (m_runner.findExecutable(program).isEmpty()) {
            return fail(ErrorCode::NotFound, {USK_TEXT("The program %1 is not installed."), {program}});
        }
    }
    return {};
}

IoMonitor PlanExecutor::monitor() const
{
    return {[this](double fraction, double speed) {
                m_observer.progress((m_weightDone + fraction * m_weightStep) / m_weightTotal, speed);
            },
            [this] { return m_observer.isCancelled(); }};
}

Result<QJsonObject> PlanExecutor::execute(const StorageRequest& request)
{
    m_request = request;
    m_data = {};
    const auto drive = verifyDrive();
    if (!drive) {
        return std::unexpected(drive.error());
    }
    m_disk = drive->disk.path;
    const auto plan = buildPlan(request, *drive);
    if (!plan) {
        return std::unexpected(plan.error());
    }
    // Everything that can be verified is verified before the first change.
    USK_TRY(checkPrograms(*plan));
    m_observer.planReady(*plan);

    // Without the lock, udev reads the partition table again, and the partitions disappear for a
    // moment. The operation ends when they are back, so another one can start at once.
    const Guard settle([this, destructive = request.isDestructive()] {
        if (destructive) {
            (void)m_runner.run({"udevadm", {"settle", "--timeout=20"}});
        }
    });
    auto lock = m_system.lockDrive(m_disk);
    if (!lock) {
        return std::unexpected(lock.error());
    }
    // The volumes are closed even after a failure or a cancellation.
    const Guard closeMappings([this, mappings = plan->mappings] {
        for (const auto& mapping : mappings) {
            if (m_system.nodeExists("/dev/mapper/" + mapping)) {
                (void)m_runner.run({"cryptsetup", {"close", mapping}});
            }
        }
    });

    m_weightDone = 0;
    m_weightTotal = 0;
    for (const auto& step : plan->steps) {
        m_weightTotal += step.weight;
    }
    for (int i = 0; i < plan->steps.size(); ++i) {
        const auto& step = plan->steps[i];
        if (m_observer.isCancelled()) {
            return fail(ErrorCode::Cancelled, USK_TEXT("The operation was cancelled."));
        }
        // The drive can be replaced between two steps, and the kernel can reuse its name.
        USK_TRY(verifyDrive());
        m_observer.stepStarted(i);
        m_weightStep = step.weight;
        USK_TRY(std::visit([this](const auto& action) { return run(action); }, step.action));
        m_weightDone += step.weight;
        m_observer.progress(m_weightDone / m_weightTotal, 0);
    }
    return m_data;
}

Status PlanExecutor::run(const ReleaseStep&)
{
    const auto drive = verifyDrive();
    if (!drive) {
        return std::unexpected(drive.error());
    }
    // From the leaves to the trunk: a file system before the encrypted volume that contains it.
    const std::function<Status(const Volume&)> release = [&](const Volume& volume) -> Status {
        for (const auto& child : volume.children) {
            USK_TRY(release(child));
        }
        for (const auto& point : volume.mountPoints) {
            USK_TRY(m_system.unmount(point));
        }
        if (volume.type == "crypt") {
            USK_TRY(m_runner.runChecked({"cryptsetup", {"close", volume.path.section(u'/', -1)}}));
        }
        return {};
    };
    return release(drive->disk);
}

Status PlanExecutor::run(const CommandStep& step)
{
    auto request = step.request;
    request.cancelled = [this] { return m_observer.isCancelled(); };
    request.input += step.secret.reveal();
    Mount key;
    if (!step.newKey.isEmpty()) {
        auto file = m_system.createKeyFile(step.newKey);
        if (!file) {
            return std::unexpected(file.error());
        }
        key = std::move(*file);
        request.arguments.replaceInStrings("{key}", key.path);
    }
    const auto output = m_runner.runChecked(request);
    if (!step.secret.isEmpty()) {
        wipeBytes(request.input);
    }
    USK_TRY(output);
    return {};
}

Status PlanExecutor::run(const WaitForNodesStep& step)
{
    for (int attempt = 0; attempt < 100; ++attempt) {
        if (std::ranges::all_of(step.nodes, [this](const auto& node) { return m_system.nodeExists(node); })) {
            return {};
        }
        if (attempt == 20) {
            (void)m_runner.run({"partx", {"--update", m_disk}});
        }
        QThread::msleep(100);
    }
    return fail(ErrorCode::Timeout, USK_TEXT("The new partitions did not appear. Reconnect the drive."));
}

Status PlanExecutor::run(const FillStep& step)
{
    auto target = BlockTarget::open(m_disk, BlockTarget::Mode::ReadWrite);
    return target ? fillTarget(*target, step.pass, step.verify, monitor()) : std::unexpected(target.error());
}

Status PlanExecutor::run(const ChecksumStep& step)
{
    const auto file = m_system.openAsUser(step.image, ISystemPort::Access::Read);
    if (!file) {
        return std::unexpected(file.error());
    }
    const auto actual = hashFile(file->get(), monitor());
    if (!actual) {
        return std::unexpected(actual.error());
    }
    if (*actual != step.sha256.toLower()) {
        return fail(ErrorCode::Integrity, USK_TEXT("The image does not match its checksum. Download it again."),
                    "SHA-256: " + *actual);
    }
    return {};
}

Status PlanExecutor::run(const WriteImageStep& step)
{
    auto file = m_system.openAsUser(step.image, ISystemPort::Access::Read);
    if (!file) {
        return std::unexpected(file.error());
    }
    auto source = ImageSource::open(std::move(*file));
    if (!source) {
        return std::unexpected(source.error());
    }
    auto target = BlockTarget::open(m_disk, BlockTarget::Mode::ReadWrite);
    if (!target) {
        return std::unexpected(target.error());
    }
    const auto result = writeImage(*source, *target, step.verify, monitor());
    if (!result) {
        return std::unexpected(result.error());
    }
    m_data["bytes"] = QString::number(result->bytes);
    m_data["sha256"] = result->sha256;
    m_data["writeSpeed"] = result->bytesPerSecond;
    m_data["verified"] = step.verify;
    return {};
}

Status PlanExecutor::run(const CheckFilesStep& step)
{
    const auto file = m_system.openAsUser(step.image, ISystemPort::Access::Read);
    if (!file) {
        return std::unexpected(file.error());
    }
    const auto image = m_system.mountImage(*file);
    if (!image) {
        return std::unexpected(image.error());
    }
    return IsoExtractor(m_runner, BootConfigPatcher({}), {}).check(image->path, step.capacity);
}

Status PlanExecutor::run(const ExtractIsoStep& step)
{
    const auto file = m_system.openAsUser(step.image, ISystemPort::Access::Read);
    if (!file) {
        return std::unexpected(file.error());
    }
    // The volume label is at a fixed position of the primary descriptor of ISO 9660.
    QByteArray label(32, '\0');
    if (::pread(file->get(), label.data(), 32, 16 * 2048 + 40) != 32) {
        return fail(ErrorCode::Format, USK_TEXT("The image cannot be read."));
    }
    auto volume = m_system.mountVolume(step.node, "vfat");
    if (!volume) {
        return std::unexpected(volume.error());
    }
    {
        const auto image = m_system.mountImage(*file);
        if (!image) {
            return std::unexpected(image.error());
        }
        const IsoExtractor extractor(
            m_runner,
            BootConfigPatcher({step.persistence, step.encryptedPersistence, QString::fromLatin1(label).trimmed(),
                               FilesystemCatalog::normalizeLabel(*FilesystemCatalog::find("vfat"), step.label)}),
            [this](const Message& text) { m_observer.message(text); });
        USK_TRY(extractor.copy(image->path, volume->path, monitor()));
        if (step.legacyBoot) {
            USK_TRY(extractor.installLegacyBoot(m_disk, volume->path, monitor()));
        }
    }
    volume->guard.release(); // Unmounting writes the cached data.
    return {};
}

Status PlanExecutor::run(const PrepareRootStep& step)
{
    const auto drive = verifyDrive();
    USK_TRY(drive);
    const Volume* found = nullptr;
    const auto volumes = drive->allVolumes();
    for (const auto& volume : volumes) {
        if (volume.path == step.node) {
            found = &volume;
        }
    }
    // udev is locked out, so lsblk may not know the new type yet. blkid reads the drive.
    QString filesystem = found != nullptr ? found->filesystem : QString();
    const auto probe = m_runner.run({"blkid", {"--probe", "--output", "value", "--match-tag", "TYPE", step.node}});
    if (probe && probe->succeeded()) {
        filesystem = probe->text().trimmed();
    }
    const auto volume = m_system.mountVolume(step.node, filesystem);
    if (!volume) {
        return std::unexpected(volume.error());
    }
    const auto path = QFile::encodeName(volume->path);
    if (step.giveToUser && ::chown(path.constData(), m_system.userId(), m_system.groupId()) != 0) {
        return failErrno(USK_TEXT("Cannot change the owner of the volume."));
    }
    if (!step.fileName.isEmpty()) {
        QFile file(volume->path + '/' + step.fileName);
        if (!file.open(QIODevice::WriteOnly) || file.write(step.content) != step.content.size()) {
            return fail(ErrorCode::Io, {USK_TEXT("Cannot create the file %1."), {step.fileName}}, file.errorString());
        }
    }
    return {};
}

Status PlanExecutor::run(const AcquireStep& step)
{
    const auto source = BlockTarget::open(m_disk, BlockTarget::Mode::Read);
    if (!source) {
        return std::unexpected(source.error());
    }
    const auto output = m_system.openAsUser(step.output, ISystemPort::Access::Create);
    if (!output) {
        return std::unexpected(output.error());
    }
    const auto started = QDateTime::currentDateTimeUtc();
    const auto result = usk::acquire(*source, output->get(), monitor());
    if (!result) {
        return std::unexpected(result.error());
    }
    m_data = {{"format", "raw"},
              {"device", m_request.device.toJson()},
              {"started", started.toString(Qt::ISODate)},
              {"finished", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
              {"bytes", QString::number(result->bytes)},
              {"sha256", result->sha256},
              {"sha512", result->sha512},
              {"readSpeed", result->bytesPerSecond}};
    // The report stays next to the copy, with everything that is needed to verify it later.
    const auto report = m_system.openAsUser(step.output + ".json", ISystemPort::Access::Create);
    if (!report) {
        return std::unexpected(report.error());
    }
    const auto json = QJsonDocument(m_data).toJson();
    if (::write(report->get(), json.constData(), static_cast<size_t>(json.size())) != json.size()) {
        return failErrno({USK_TEXT("Cannot create the file %1."), {step.output + ".json"}});
    }
    return {};
}

Status PlanExecutor::run(const CapacityTestStep& step)
{
    auto target = BlockTarget::open(m_disk, BlockTarget::Mode::ReadWrite);
    if (!target) {
        return std::unexpected(target.error());
    }
    const auto result = testCapacity(*target, step.complete, monitor());
    if (!result) {
        return std::unexpected(result.error());
    }
    m_data = {{"announced", QString::number(result->announced)},
              {"verified", QString::number(result->verified)},
              {"genuine", result->isGenuine()},
              {"badBlocks", result->badBlocks},
              {"testedBlocks", result->testedBlocks},
              {"writeSpeed", result->writeSpeed},
              {"readSpeed", result->readSpeed}};
    return {};
}

Status PlanExecutor::run(const BenchmarkStep&)
{
    const auto target = BlockTarget::open(m_disk, BlockTarget::Mode::Read);
    if (!target) {
        return std::unexpected(target.error());
    }
    const auto result = benchmark(*target, monitor());
    if (!result) {
        return std::unexpected(result.error());
    }
    m_data = {{"readSpeed", result->sequentialRead},
              {"randomReads", result->randomRead},
              {"averageLatencyMs", result->averageLatencyMs},
              {"slowestLatencyMs", result->slowestLatencyMs}};
    return {};
}

Status PlanExecutor::run(const KeepOneKeyStep& step)
{
    const auto dump = m_runner.runChecked({"cryptsetup", {"luksDump", step.node}});
    USK_TRY(dump);
    // LUKS1: "Key Slot 0: ENABLED". LUKS2: "  0: luks2", in the section "Keyslots:".
    static const QRegularExpression slot(R"(^(Key Slot \d+: ENABLED|\s+\d+: luks2)\s*$)",
                                         QRegularExpression::MultilineOption);
    int count = 0;
    auto matches = slot.globalMatch(dump->text());
    while (matches.hasNext()) {
        matches.next();
        ++count;
    }
    if (count < 2) {
        return fail(ErrorCode::Unsafe, USK_TEXT("This is the last passphrase. Without it, the data "
                                                "would be lost forever."));
    }
    return {};
}

Status PlanExecutor::run(const FlushStep&)
{
    auto target = BlockTarget::open(m_disk, BlockTarget::Mode::ReadWrite);
    return target ? target->flush() : std::unexpected(target.error());
}

Status PlanExecutor::run(const HardwareEraseStep&)
{
    // From the most to the least complete. A USB bridge often refuses these commands, so a
    // refusal is not a failure: the passes that follow do not depend on it.
    struct Method
    {
        const char* name;
        const char* program;
        QStringList arguments;
    };
    const QList<Method> methods{
        {"SCSI SANITIZE (block erase)", "sg_sanitize", {"--block", "--ause", "--quick", m_disk}},
        {"SCSI SANITIZE (cryptographic erase)", "sg_sanitize", {"--crypto", "--ause", "--quick", m_disk}},
        {"Secure discard", "blkdiscard", {"--force", "--secure", m_disk}},
        {"Discard", "blkdiscard", {"--force", m_disk}},
    };
    for (const auto& method : methods) {
        if (m_runner.findExecutable(method.program).isEmpty()) {
            continue;
        }
        const auto output = m_runner.run(
            {method.program, method.arguments, {}, std::chrono::hours(4), [this] { return m_observer.isCancelled(); }});
        if (output && output->succeeded()) {
            m_data["hardwareErase"] = method.name;
            m_observer.message({USK_TEXT("The drive erased itself with this command: %1"), {method.name}});
            return {};
        }
        if (!output && output.error().code == ErrorCode::Cancelled) {
            return std::unexpected(output.error());
        }
    }
    m_data["hardwareErase"] = "unsupported";
    m_observer.message(USK_TEXT("The drive does not support a hardware erasure. Its spare blocks may "
                                "keep old data that only a laboratory could read."));
    return {};
}

Status PlanExecutor::run(const WipeFreeSpaceStep& step)
{
    const auto volume = m_system.mountVolume(step.node, step.filesystem);
    if (!volume) {
        return std::unexpected(volume.error());
    }
    const auto bytes = wipeFreeSpace(volume->path, monitor());
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    m_data["bytes"] = QString::number(*bytes);
    return {};
}

Status PlanExecutor::run(const VeraCryptStep& step)
{
    auto target = BlockTarget::open(step.node, BlockTarget::Mode::ReadWrite);
    return target ? createVeraCryptVolume(*target, step.passphrase) : std::unexpected(target.error());
}

Status PlanExecutor::run(const CertificateStep& step)
{
    m_data["device"] = m_request.device.toJson();
    m_data["method"] = step.profile;
    m_data["passes"] = step.passes;
    m_data["verified"] = step.verified;
    m_data["finished"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    return {};
}

} // namespace usk

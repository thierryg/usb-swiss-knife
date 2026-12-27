#include "core/common/Units.h"
#include "core/storage/BootConfigPatcher.h"
#include "core/storage/FilesystemCatalog.h"
#include "core/storage/Plan.h"
#include "core/storage/SafetyGuard.h"
#include "support/Fakes.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>

using namespace usk;
using ::testing::HasSubstr;
using Kind = EncryptionOptions::Kind;

namespace {

QStringList commandsOf(const Plan& plan)
{
    QStringList lines;
    for (const auto& step : plan.steps) {
        if (const auto line = step.commandLine(); !line.isEmpty()) {
            lines << line;
        }
    }
    return lines;
}

Result<Plan> plan(StorageOperation operation, const Drive& drive = sampleDrive())
{
    return buildPlan({drive.identity, std::move(operation)}, drive);
}

EncryptionOptions encryption(Kind kind)
{
    EncryptionOptions options;
    options.kind = kind;
    options.passphrase = Secret(QByteArray("correct horse battery staple"));
    return options;
}

PartitionSpec partition(const QString& filesystem, quint64 size = 0)
{
    PartitionSpec spec;
    spec.filesystem = filesystem;
    spec.size = size;
    spec.label = "NAME";
    return spec;
}

/// Every kind of operation, with valid values.
QList<StorageOperation> everyOperation()
{
    LiveUsbRequest live{"/images/live.iso"};
    live.persistenceSize = GiB;
    live.persistenceEncryption = encryption(Kind::Luks2);
    live.dataPartition = true;
    auto encrypted = partition("ext4");
    encrypted.encryption = encryption(Kind::Luks2);
    encrypted.options = {{"journal", "no"}};
    return {LayoutRequest{PartitionTable::Gpt, EraseMethod::Zero, {partition("vfat", GiB), encrypted}},
            FormatPartitionRequest{1, partition("exfat")},
            AddPartitionRequest{partition("btrfs")},
            DeletePartitionRequest{2},
            EraseRequest{EraseProfile::Dod, true, true},
            WriteImageRequest{"/images/system.img", QString(64, 'a'), true},
            live,
            AcquireRequest{"/home/user/copy.img"},
            CapacityTestRequest{true},
            BenchmarkRequest{},
            LuksKeyRequest{2, LuksKeyRequest::Action::Change, Secret(QByteArray("previous secret 1")),
                           Secret(QByteArray("following secret 2"))},
            WipeFreeSpaceRequest{1},
            UnlockRequest{2, Kind::VeraCrypt, Secret(QByteArray("volume secret 3"))}};
}

} // namespace

TEST(BlockInventoryTest, ReadsLsblk)
{
    const QTemporaryDir sysfs;
    const auto usb = sysfs.path() + "/devices/pci0/usb3/3-2/3-2.1";
    const auto block = usb + "/3-2.1:1.0/host6/target6:0:0/6:0:0:0/block/sdz";
    writeFile(block + "/diskseq", "42\n");
    writeFile(block + "/sdz1/partition", "1\n");
    writeFile(block + "/sdz1/start", "2048\n");
    writeFile(usb + "/idVendor", "0951\n");
    writeFile(usb + "/idProduct", "1666\n");
    writeFile(usb + "/serial", "SERIAL\n");
    QDir().mkpath(sysfs.path() + "/class/block");
    QDir().mkpath(sysfs.path() + "/bus/usb/devices");
    QFile::link(block, sysfs.path() + "/class/block/sdz");
    QFile::link(block + "/sdz1", sysfs.path() + "/class/block/sdz1");
    QFile::link(usb, sysfs.path() + "/bus/usb/devices/3-2.1");

    FakeRunner runner;
    runner.answer("lsblk", R"({"blockdevices":[
      {"name":"loop0","path":"/dev/loop0","kname":"loop0","type":"loop","size":100},
      {"name":"nvme0n1","path":"/dev/nvme0n1","kname":"nvme0n1","type":"disk","size":1000,"tran":"nvme"},
      {"name":"sdy","path":"/dev/sdy","kname":"sdy","type":"disk","size":0,"tran":"usb"},
      {"name":"sdz","path":"/dev/sdz","kname":"sdz","type":"disk","size":32000000000,"ro":false,"rm":true,"tran":"usb",
       "vendor":"Kingston ","model":"DataTraveler","serial":"BRIDGE","pttype":"gpt","log-sec":512,"mountpoints":[null],
       "children":[{"name":"sdz1","path":"/dev/sdz1","kname":"sdz1","type":"part","size":1000,"fstype":"vfat",
                    "label":"KEY","mountpoints":["/media/u/KEY"],"fsused":"500"}]}]})");
    const LsblkInventory inventory(runner, sysfs.path());
    EXPECT_EQ(inventory.drives()->size(), 2);
    const auto drives = inventory.usbDrives();
    ASSERT_TRUE(drives) << why(drives);
    ASSERT_EQ(drives->size(), 1);
    const auto& drive = drives->first();
    EXPECT_EQ(drive.identity, (DeviceIdentity{"/dev/sdz", "3-2.1", "0951:1666", "SERIAL", 32000000000ULL, 42}));
    ASSERT_EQ(drive.disk.children.size(), 1);
    EXPECT_EQ(drive.disk.children[0].number, 1);
    EXPECT_EQ(drive.disk.children[0].start, MiB);
    EXPECT_EQ(drive.disk.children[0].used, 500U);
    EXPECT_TRUE(drive.disk.children[0].isMounted());
    EXPECT_FALSE(drive.disk.isMounted());
    EXPECT_FALSE(inventory.parse("not json"));
}

TEST(SafetyGuardTest, AcceptsAUsbDriveOfTheDesktop)
{
    EXPECT_TRUE(SafetyGuard::blockers(sampleDrive()).isEmpty());
}

TEST(SafetyGuardTest, RefusesTheDrivesOfTheSystem)
{
    const auto refused = [](const std::function<void(Drive&)>& change) {
        auto drive = sampleDrive();
        change(drive);
        return !SafetyGuard::blockers(drive).isEmpty();
    };
    EXPECT_TRUE(refused([](Drive& d) { d.identity.usbId.clear(); }));
    EXPECT_TRUE(refused([](Drive& d) { d.disk.readOnly = true; }));
    EXPECT_TRUE(refused([](Drive& d) { d.disk.children[0].mountPoints = {"/"}; }));
    EXPECT_TRUE(refused([](Drive& d) { d.disk.children[0].mountPoints = {"/home"}; }));
    EXPECT_TRUE(refused([](Drive& d) { d.disk.children[0].mountPoints = {"/mediation"}; }));
    EXPECT_TRUE(refused([](Drive& d) { d.disk.children[0].mountPoints = {"[SWAP]"}; }));
    // The system can be on an encrypted volume, deeper in the tree.
    EXPECT_TRUE(refused([](Drive& d) {
        Volume root{"/dev/mapper/root", "dm-0", "crypt"};
        root.mountPoints = {"/"};
        d.disk.children[1].children = {root};
    }));
    EXPECT_TRUE(refused([](Drive& d) { d.disk.children[1].children = {Volume{"/dev/mapper/vg", "dm-1", "lvm"}}; }));
}

TEST(SafetyGuardTest, DetectsAnotherDriveWithTheSameName)
{
    const auto drive = sampleDrive();
    EXPECT_TRUE(SafetyGuard::locate({drive}, drive.identity, true));
    for (const auto& change : QList<std::function<void(DeviceIdentity&)>>{
             [](auto& i) { i.serial = "X"; }, [](auto& i) { i.size -= 512; }, [](auto& i) { i.usbId = "3-3"; },
             [](auto& i) { i.vendorProduct = "0000:0000"; }, [](auto& i) { ++i.diskSequence; }}) {
        auto other = drive.identity;
        change(other);
        const auto result = SafetyGuard::locate({drive}, other, true);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().code, ErrorCode::Unsafe);
    }
    EXPECT_EQ(SafetyGuard::locate({}, drive.identity, true).error().code, ErrorCode::NotFound);
}

class FilesystemTest : public ::testing::TestWithParam<QString>
{
};

TEST_P(FilesystemTest, HasACompleteDescription)
{
    const auto* filesystem = FilesystemCatalog::find(GetParam());
    ASSERT_NE(filesystem, nullptr);
    EXPECT_FALSE(filesystem->summary.isEmpty());
    EXPECT_FALSE(filesystem->gptType.isEmpty());
    EXPECT_FALSE(filesystem->mbrType.isEmpty());
    EXPECT_GT(filesystem->labelLength, 0);
}

TEST_P(FilesystemTest, EveryOptionAcceptsItsOwnValuesOnly)
{
    const auto& filesystem = *FilesystemCatalog::find(GetParam());
    for (const auto& option : filesystem.options) {
        const auto id = option.id.toStdString();
        QStringList values{option.defaultValue};
        for (const auto& choice : option.choices) {
            values << choice.value;
        }
        for (const auto& value : values) {
            if (!value.isEmpty()) {
                EXPECT_TRUE(FilesystemCatalog::validate(filesystem, {}, {{option.id, value}}, 0))
                    << id << '=' << value.toStdString();
            }
        }
        EXPECT_FALSE(FilesystemCatalog::validate(filesystem, {}, {{option.id, "--bad;value"}}, 0)) << id;
    }
    EXPECT_FALSE(FilesystemCatalog::validate(filesystem, {}, {{"unknown", "1"}}, 0));
}

TEST_P(FilesystemTest, TheNodeIsTheLastArgument)
{
    const auto& filesystem = *FilesystemCatalog::find(GetParam());
    const auto command = FilesystemCatalog::formatCommand(filesystem, "/dev/sdz1", "NAME", {}, 512, false);
    EXPECT_TRUE(command.arguments.contains("/dev/sdz1"));
    EXPECT_TRUE(command.arguments.join(' ').contains("NAME"));
    EXPECT_EQ(command.program, filesystem.program);
}

TEST_P(FilesystemTest, RefusesDangerousNames)
{
    const auto& filesystem = *FilesystemCatalog::find(GetParam());
    EXPECT_FALSE(FilesystemCatalog::validate(filesystem, QString(300, 'x'), {}, 0));
    EXPECT_FALSE(FilesystemCatalog::validate(filesystem, "a\nb", {}, 0));
}

INSTANTIATE_TEST_SUITE_P(All, FilesystemTest,
                         ::testing::Values("vfat", "exfat", "ntfs", "ext4", "ext3", "ext2", "btrfs", "xfs", "f2fs",
                                           "udf"),
                         [](const auto& item) { return item.param.toStdString(); });

TEST(StorageRequestTest, SurvivesJson)
{
    for (const auto& operation : everyOperation()) {
        const StorageRequest request{sampleDrive().identity, operation};
        ASSERT_TRUE(request.validate()) << why(request.validate());
        // Through text, as between the interface and the helper.
        const auto json = QJsonDocument(request.toJson()).toJson(QJsonDocument::Compact);
        EXPECT_FALSE(json.contains('\n'));
        const auto copy = StorageRequest::fromJson(QJsonDocument::fromJson(json).object());
        ASSERT_TRUE(copy) << json.toStdString() << why(copy);
        EXPECT_EQ(copy->operation.index(), operation.index());
        EXPECT_EQ(copy->toJson(), request.toJson()) << json.toStdString();
    }
}

TEST(StorageRequestTest, OnlyReadingIsNotDestructive)
{
    for (const auto& operation : everyOperation()) {
        const bool reading = std::holds_alternative<AcquireRequest>(operation) ||
                             std::holds_alternative<BenchmarkRequest>(operation) ||
                             std::holds_alternative<UnlockRequest>(operation);
        EXPECT_EQ((StorageRequest{sampleDrive().identity, operation}).isDestructive(), !reading);
    }
}

TEST(StorageRequestTest, RefusesInvalidValues)
{
    const auto valid = [](const StorageOperation& operation, const QString& node = "/dev/sdz") {
        return StorageRequest{{node, {}, {}, {}, 1000}, operation}.validate().has_value();
    };
    EXPECT_FALSE(valid(BenchmarkRequest{}, "/dev/../etc/passwd"));
    EXPECT_FALSE(valid(BenchmarkRequest{}, "sdz"));
    EXPECT_FALSE(valid(BenchmarkRequest{}, "/dev/sdz; rm"));
    EXPECT_FALSE(valid(WriteImageRequest{"relative.img"}));
    EXPECT_FALSE(valid(WriteImageRequest{"/a.img", "123"}));
    EXPECT_FALSE(valid(LayoutRequest{}));
    EXPECT_FALSE(valid(LayoutRequest{PartitionTable::Gpt, EraseMethod::Quick, {partition("vfat"), partition("ext4")}}));
    EXPECT_FALSE(valid(LayoutRequest{PartitionTable::Gpt, EraseMethod::Quick, {partition("reiserfs")}}));
    EXPECT_FALSE(
        valid(LayoutRequest{PartitionTable::Mbr, EraseMethod::Quick, QList<PartitionSpec>(5, partition("vfat", GiB))}));
    auto weak = partition("ext4");
    weak.encryption = encryption(Kind::Luks2);
    weak.encryption.passphrase = Secret(QByteArray("abc"));
    EXPECT_FALSE(valid(AddPartitionRequest{weak}));
    weak.encryption = encryption(Kind::BitLocker);
    EXPECT_FALSE(valid(AddPartitionRequest{weak})); // Linux cannot create BitLocker volumes.
    LiveUsbRequest live{"/a.iso"};
    live.persistenceSize = MiB;
    EXPECT_FALSE(valid(live));
    EXPECT_FALSE(valid(DeletePartitionRequest{0}));
    EXPECT_FALSE(StorageRequest::fromJson({}));
    EXPECT_FALSE(StorageRequest::fromJson({{"operation", "shell"}}));
}

TEST(EraseProfileTest, PassesOfTheStandards)
{
    EXPECT_EQ(passesOf(EraseProfile::Clear).size(), 1);
    EXPECT_EQ(passesOf(EraseProfile::Dod).size(), 3);
    EXPECT_EQ(passesOf(EraseProfile::Vsitr).size(), 7);
    EXPECT_FALSE(passesOf(EraseProfile::Maximum).last().random);
}

TEST(PlanTest, NoSecretIsVisible)
{
    for (const auto& operation : everyOperation()) {
        const auto result = plan(operation);
        ASSERT_TRUE(result) << why(result);
        EXPECT_FALSE(result->steps.isEmpty());
        for (const auto& step : result->steps) {
            const auto line = step.commandLine() + step.title.english();
            for (const char* secret : {"correct horse", "secret 1", "secret 2", "secret 3"}) {
                EXPECT_FALSE(line.contains(secret)) << line.toStdString();
            }
        }
    }
}

TEST(PlanTest, DestructivePlansStartByReleasingTheDrive)
{
    for (const auto& operation : everyOperation()) {
        const StorageRequest request{sampleDrive().identity, operation};
        const auto result = plan(operation);
        ASSERT_TRUE(result);
        if (!request.isDestructive() || std::holds_alternative<LuksKeyRequest>(operation)) {
            continue;
        }
        bool released = false;
        for (const auto& step : result->steps) {
            released = released || std::holds_alternative<ReleaseStep>(step.action);
            const bool reading = std::holds_alternative<ChecksumStep>(step.action) ||
                                 std::holds_alternative<CheckFilesStep>(step.action);
            EXPECT_TRUE(released || reading) << step.title.english().toStdString();
        }
        EXPECT_TRUE(released);
    }
}

TEST(PlanTest, LayoutWithEncryption)
{
    const auto result = plan(everyOperation()[0]);
    ASSERT_TRUE(result) << why(result);
    const auto lines = commandsOf(*result).join('\n').toStdString();
    EXPECT_THAT(lines, HasSubstr("wipefs"));
    EXPECT_THAT(lines, HasSubstr("sfdisk"));
    EXPECT_THAT(lines, HasSubstr("mkfs.vfat"));
    EXPECT_THAT(lines, HasSubstr("luksFormat"));
    EXPECT_THAT(lines, HasSubstr("argon2id"));
    EXPECT_THAT(lines, HasSubstr("^has_journal"));
    EXPECT_FALSE(result->mappings.isEmpty());
}

TEST(PlanTest, ErasureDestroysTheKeysFirst)
{
    const auto result = plan(EraseRequest{});
    ASSERT_TRUE(result);
    const auto lines = commandsOf(*result);
    EXPECT_TRUE(lines.first().contains("luksErase")) << lines.join('\n').toStdString();
    EXPECT_TRUE(std::holds_alternative<CertificateStep>(result->steps.last().action));
}

TEST(PlanTest, RefusesWhatDoesNotFit)
{
    const auto drive = sampleDrive(2'000'000'000);
    EXPECT_FALSE(plan(LayoutRequest{PartitionTable::Gpt, EraseMethod::Quick, {partition("vfat", 3 * GiB)}}, drive));
    LiveUsbRequest live{"/images/live.iso"};
    live.persistenceSize = 2 * GiB;
    EXPECT_FALSE(plan(live, drive));
    EXPECT_FALSE(plan(FormatPartitionRequest{9, partition("vfat")}));
    EXPECT_FALSE(plan(DeletePartitionRequest{9}));
}

TEST(PlanTest, RequiredProgramsAreListedOnce)
{
    const auto result = plan(everyOperation()[0]);
    ASSERT_TRUE(result);
    const auto programs = requiredPrograms(*result);
    EXPECT_EQ(QSet<QString>(programs.begin(), programs.end()).size(), programs.size());
    EXPECT_TRUE(programs.contains("cryptsetup"));
}

TEST(BootConfigPatcherTest, AddsThePersistence)
{
    const BootConfigPatcher debian({true, false, "ISO LABEL", "LIVE"});
    EXPECT_EQ(debian.patch("\tlinux /live/vmlinuz boot=live quiet\n"),
              "\tlinux /live/vmlinuz boot=live quiet persistence\n");
    EXPECT_EQ(debian.patch("  append boot=live --- quiet\r\n"), "  append boot=live persistence --- quiet\r\n");
    EXPECT_EQ(debian.patch("linux boot=live persistence\n"), "linux boot=live persistence\n"); // Only once.
    EXPECT_EQ(debian.patch("menuentry boot=live {\n"), "menuentry boot=live {\n");
    EXPECT_EQ(debian.patch("linux /casper/vmlinuz quiet"), "linux /casper/vmlinuz quiet persistent");
    EXPECT_EQ(debian.patch("linux /x root=live:CDLABEL=ISO\\x20LABEL ro"), "linux /x root=live:CDLABEL=LIVE ro");
    EXPECT_TRUE(BootConfigPatcher({true, true}).patch("linux boot=live").contains("persistence-encryption=luks"));
    EXPECT_EQ(BootConfigPatcher({}).patch("linux boot=live"), "linux boot=live");
}

TEST(BootConfigPatcherTest, RecognizesTheMenus)
{
    EXPECT_TRUE(BootConfigPatcher::isBootConfig("boot/grub/GRUB.CFG"));
    EXPECT_TRUE(BootConfigPatcher::isBootConfig("loader/entries/arch.conf"));
    EXPECT_FALSE(BootConfigPatcher::isBootConfig("etc/some.conf"));
    EXPECT_FALSE(BootConfigPatcher::isBootConfig("live/filesystem.squashfs"));
}

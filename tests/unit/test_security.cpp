#include "core/common/FileSystem.h"
#include "core/security/SecurityAudit.h"
#include "core/security/SupportBundle.h"
#include "support/Fakes.h"

#include <QJsonDocument>

using namespace usk;

namespace {

QStringList ids(const QList<Finding>& findings)
{
    QStringList list;
    for (const auto& finding : findings) {
        EXPECT_FALSE(finding.message.isEmpty());
        EXPECT_FALSE(finding.advice.isEmpty());
        list << finding.id;
    }
    return list;
}

} // namespace

TEST(AuditTest, NormalDevicesAreNotSuspicious)
{
    EXPECT_TRUE(ids(auditDevices(sampleDevices())).isEmpty());
}

TEST(AuditTest, DetectsTheAttackDevices)
{
    const auto storage = interface(8, 6, 0x50, "usb-storage");
    const auto keyboard = interface(3, 1, 1, "usbhid", 1);
    EXPECT_TRUE(ids(auditDevices({device("1-1", 1, 2, "Drive", {storage, keyboard})})).contains("hid.storage"));
    EXPECT_TRUE(ids(auditDevices({device("1-1", 1, 2, "Board", {interface(2, 2, 1, "cdc_acm"), keyboard})}))
                    .contains("hid.serial"));
    EXPECT_TRUE(ids(auditDevices({device("1-1", 1, 2, "Net", {interface(2, 6, 0, "cdc_ether"), keyboard})}))
                    .contains("network.composite"));
    EXPECT_TRUE(ids(auditDevices({device("1-1", 0, 2, "None", {keyboard})})).contains("identity.invalid"));
    EXPECT_TRUE(ids(auditDevices({device("1-1", 1, 2, "Drive", {storage})})).contains("storage.serial"));
    auto twin = sampleDevices()[2];
    auto other = twin;
    other.id = "3-9";
    EXPECT_TRUE(ids(auditDevices({twin, other})).contains("identity.duplicate"));
}

TEST(HistoryTest, RecordsTheConnections)
{
    const QTemporaryDir directory;
    const auto path = directory.filePath("history.json");
    const auto now = QDateTime::currentDateTimeUtc();
    auto devices = sampleDevices();
    {
        DeviceHistory history(path);
        EXPECT_TRUE(history.update(devices, now).isEmpty()); // Present at startup.
        const auto drive = devices.takeAt(2);
        const auto gone = history.update(devices, now);
        ASSERT_EQ(gone.size(), 1);
        EXPECT_FALSE(gone[0].connected);
        EXPECT_EQ(gone[0].serial, drive.serial);
        devices.insert(2, drive);
        EXPECT_TRUE(history.update(devices, now).first().connected);
        ASSERT_TRUE(history.save());
    }
    DeviceHistory history(path);
    EXPECT_EQ(history.events().size(), 2);
    ASSERT_NE(history.find(devices[2]), nullptr);
    EXPECT_EQ(history.find(devices[2])->connections, 2);
    ASSERT_TRUE(history.clear());
    EXPECT_TRUE(DeviceHistory(path).events().isEmpty());
}

TEST(HistoryTest, DetectsADeviceThatChanged)
{
    const QTemporaryDir directory;
    DeviceHistory history(directory.filePath("history.json"));
    auto devices = sampleDevices();
    history.update(devices, QDateTime::currentDateTime());
    EXPECT_TRUE(ids(auditDevices(devices, &history)).isEmpty());
    devices[2].interfaces << interface(3, 1, 1, "usbhid", 1);
    history.update(devices, QDateTime::currentDateTime()); // The reference is not replaced.
    EXPECT_TRUE(ids(auditDevices(devices, &history)).contains("identity.changed"));
}

TEST(HistoryTest, ADamagedFileIsIgnored)
{
    const QTemporaryDir directory;
    writeFile(directory.filePath("history.json"), "{broken");
    EXPECT_TRUE(DeviceHistory(directory.filePath("history.json")).events().isEmpty());
}

TEST(UdevTest, FindsTheOpenRules)
{
    const QTemporaryDir directory;
    writeFile(directory.filePath("50-a.rules"),
              "# MODE=\"0666\"\nSUBSYSTEM==\"usb\", MODE=\"0660\", TAG+=\"uaccess\"\n");
    EXPECT_TRUE(auditUdevRules({directory.path()}).isEmpty());
    writeFile(directory.filePath("60-b.rules"),
              "SUBSYSTEM==\"usb\", MODE=\"0666\"\n\nSUBSYSTEM==\"tty\", MODE:=\"666\"\n");
    const auto findings = auditUdevRules({directory.path()});
    ASSERT_EQ(findings.size(), 1);
    EXPECT_TRUE(findings[0].message.english().contains("1, 3"));
}

TEST(AnonymizerTest, UsesStableAliases)
{
    Anonymizer anonymizer;
    anonymizer.addSecret("ABCD1234", "serial");
    anonymizer.addSecret("ABCD", "serial");
    anonymizer.addSecret("0", "serial");
    const auto text = anonymizer.apply("abcd1234 and ABCD1234, 00:11:22:33:44:55, /home/alice/x, /media/alice/KEY, 10");
    EXPECT_FALSE(text.contains("1234"));
    EXPECT_FALSE(text.contains("alice"));
    EXPECT_FALSE(text.contains("00:11"));
    EXPECT_TRUE(text.endsWith("10"));
    EXPECT_EQ(text.count("<serial-"), 2);
    EXPECT_EQ(text.section(' ', 0, 0), text.section(' ', 2, 2).remove(','));
}

TEST(SupportBundleTest, HidesThePrivateData)
{
    SupportData data{sampleDevices(), {sampleDrive()}};
    data.kernelLog = "usb 3-2.1: SerialNumber: 60A44C413FAE\nmounted on /media/alice/PUBLIC";
    const auto report = createSupportBundle(data, true);
    EXPECT_TRUE(QJsonDocument::fromJson(report).isObject());
    for (const char* secret : {"60A44C413FAE", "alice", "PUBLIC", "A1B2C3"}) {
        EXPECT_FALSE(report.contains(secret)) << secret;
    }
    EXPECT_TRUE(report.contains("0951"));
    EXPECT_TRUE(createSupportBundle(data, false).contains("60A44C413FAE"));
}

TEST(DoctorTest, ReportsTheMissingPrograms)
{
    FakeRunner runner;
    runner.setMissing({"gparted", "grub-install"});
    int missing = 0;
    for (const auto& item : checkDependencies(runner)) {
        missing += item.path.isEmpty() ? 1 : 0;
    }
    EXPECT_EQ(missing, 1); // grub2-install replaces grub-install.
}

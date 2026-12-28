#include "gui/Setup.h"

#include "core/common/FileSystem.h"
#include "gui/FileManagers.h"
#include "gui/Languages.h"
#include "gui/MainWindow.h"
#include "gui/SingleInstance.h"
#include "gui/Theme.h"
#include "gui/dialogs/AboutDialog.h"
#include "gui/dialogs/OperationDialog.h"
#include "gui/dialogs/StorageDialogs.h"
#include "gui/pages/BootPage.h"
#include "gui/pages/CameraPage.h"
#include "gui/pages/DevicesPage.h"
#include "gui/pages/ForensicsPage.h"
#include "gui/pages/PeripheralPages.h"
#include "gui/pages/SecurityPage.h"
#include "gui/pages/SettingsPage.h"
#include "gui/pages/StoragePage.h"
#include "gui/widgets/PartitionEditor.h"

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QSettings>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>

using namespace usk;

namespace {

template <typename T> T* child(QWidget* parent, const char* name)
{
    auto* found = parent->findChild<T*>(name);
    EXPECT_NE(found, nullptr) << name;
    return found;
}

void click(QWidget* parent, const char* name)
{
    auto* button = child<QPushButton>(parent, name);
    ASSERT_TRUE(button->isEnabled()) << name;
    button->click();
}

} // namespace

TEST(MainWindowTest, EveryPageOpens)
{
    SimulatedComputer computer;
    MainWindow window(*computer.model);
    window.show();
    EXPECT_EQ(window.pageIds().size(), 11);
    for (const auto& id : window.pageIds()) {
        window.showPage(id);
        QTest::qWait(1);
        EXPECT_EQ(window.currentPage(), id);
        EXPECT_FALSE(window.grab().isNull());
    }
    window.showPage("unknown");
    EXPECT_EQ(window.currentPage(), "settings");
}

TEST(MainWindowTest, FitsInASmallWindow)
{
    SimulatedComputer computer;
    MainWindow window(*computer.model);
    window.show();
    for (const auto& id : window.pageIds()) {
        window.showPage(id);
        window.resize(480, 420);
        QTest::qWait(1);
        EXPECT_LE(window.width(), 520) << id.toStdString();
    }
}

TEST(DevicesPageTest, ShowsTheTree)
{
    SimulatedComputer computer;
    DevicesPage page(*computer.model);
    auto* tree = child<QTreeWidget>(&page, "deviceTree");
    ASSERT_EQ(tree->topLevelItemCount(), 1);
    auto* controller = tree->topLevelItem(0);
    EXPECT_EQ(controller->childCount(), 4);
    EXPECT_EQ(controller->child(0)->childCount(), 3);
    EXPECT_EQ(controller->child(0)->child(0)->text(2), "0951:1666");
}

TEST(DevicesPageTest, FiltersAndKeepsTheParents)
{
    SimulatedComputer computer;
    DevicesPage page(*computer.model);
    child<QLineEdit>(&page, "search")->setText("uvcvideo");
    auto* controller = child<QTreeWidget>(&page, "deviceTree")->topLevelItem(0);
    EXPECT_FALSE(controller->isHidden());
    EXPECT_FALSE(controller->child(0)->isHidden());
    EXPECT_TRUE(controller->child(0)->child(0)->isHidden());
    EXPECT_FALSE(controller->child(0)->child(1)->isHidden());
    EXPECT_TRUE(controller->child(1)->isHidden());
}

TEST(DevicesPageTest, ShowsTheDetailsAndOpensTheTool)
{
    SimulatedComputer computer;
    DevicesPage page(*computer.model);
    QSignalSpy spy(&page, &DevicesPage::toolRequested);
    page.show();
    page.select("3-2.2");
    EXPECT_TRUE(QTest::qWaitFor([&] { return child<QTreeWidget>(&page, "details")->topLevelItemCount() > 0; }));
    click(&page, "tool");
    EXPECT_EQ(spy.value(0).value(0).toString(), "camera");
    computer.refresh(); // The selection stays.
    EXPECT_EQ(child<QTreeWidget>(&page, "deviceTree")->currentItem()->text(5), "3-2.2");
}

TEST(StoragePageTest, ActionsDependOnTheVolume)
{
    SimulatedComputer computer;
    StoragePage page(*computer.model);
    auto* volumes = child<QTreeWidget>(&page, "volumes");
    auto* disk = volumes->topLevelItem(0);
    const auto enabled = [&](const char* name) { return child<QPushButton>(&page, name)->isEnabled(); };
    volumes->setCurrentItem(disk->child(0));
    EXPECT_TRUE(enabled("mount"));
    EXPECT_EQ(child<QPushButton>(&page, "mount")->text(), "Unmount");
    EXPECT_FALSE(enabled("passphrases"));
    EXPECT_TRUE(enabled("openVolume"));
    EXPECT_TRUE(enabled("wipeFree"));
    volumes->setCurrentItem(disk->child(1));
    EXPECT_FALSE(enabled("mount"));
    EXPECT_FALSE(enabled("openVolume"));
    EXPECT_TRUE(enabled("unlock"));
    EXPECT_TRUE(enabled("passphrases"));
    volumes->setCurrentItem(disk);
    EXPECT_FALSE(enabled("formatPartition"));
    EXPECT_FALSE(enabled("delete"));
}

TEST(StoragePageTest, OpensAVolumeInTheFileManager)
{
    SimulatedComputer computer;
    StoragePage page(*computer.model);
    auto* volumes = child<QTreeWidget>(&page, "volumes");
    volumes->setCurrentItem(volumes->topLevelItem(0)->child(0));
    FileManagers::select({});
    click(&page, "openVolume");
    FileManagers::select("nemo");
    click(&page, "openVolume");
    FileManagers::select({});
    EXPECT_EQ(computer.launched, (QList<QStringList>{{"/usr/bin/xdg-open", "/media/user/PUBLIC"},
                                                     {"/usr/bin/nemo", "/media/user/PUBLIC"}}));
}

TEST(FileManagersTest, ReportsAMissingProgram)
{
    SimulatedComputer computer;
    computer.runner.setMissing({"nemo"});
    for (const QString program : {"nemo", "/nonexistent/manager", "/etc/passwd"}) {
        FileManagers::select(program);
        const auto status = FileManagers::open(computer.model->services(), "/media");
        ASSERT_FALSE(status) << program.toStdString();
        EXPECT_EQ(status.error().code, ErrorCode::NotFound);
    }
    FileManagers::select({});
    EXPECT_TRUE(computer.launched.isEmpty());
}

TEST(StoragePageTest, WithoutADriveNothingIsPossible)
{
    SimulatedComputer computer;
    StoragePage page(*computer.model);
    computer.blocks.list.clear();
    computer.refresh();
    EXPECT_FALSE(child<QPushButton>(&page, "formatDrive")->isEnabled());
    EXPECT_FALSE(child<QPushButton>(&page, "eraseDrive")->isEnabled());
}

TEST(OperationDialogTest, NeedsTheNameOfTheDrive)
{
    SimulatedComputer computer;
    OperationDialog dialog(*computer.model, sampleDrive(), EraseRequest{});
    auto* start = child<QPushButton>(&dialog, "start");
    EXPECT_FALSE(start->isEnabled());
    auto* confirmation = child<QLineEdit>(&dialog, "confirmation");
    confirmation->setText("/dev/sd");
    EXPECT_FALSE(start->isEnabled());
    confirmation->setText("/dev/sdz");
    EXPECT_TRUE(start->isEnabled());
    EXPECT_GT(child<QListWidget>(&dialog, "steps")->count(), 3);
}

TEST(OperationDialogTest, RefusesADriveOfTheSystem)
{
    SimulatedComputer computer;
    auto drive = sampleDrive();
    drive.disk.children[0].mountPoints = {"/"};
    OperationDialog dialog(*computer.model, drive, EraseRequest{});
    EXPECT_FALSE(child<QPushButton>(&dialog, "start")->isEnabled());
    EXPECT_EQ(dialog.findChild<QLineEdit*>("confirmation"), nullptr);
}

TEST(OperationDialogTest, MissingPrograms)
{
    SimulatedComputer computer;
    computer.runner.setMissing({"wipefs"});
    OperationDialog dialog(*computer.model, sampleDrive(), EraseRequest{});
    EXPECT_FALSE(child<QPushButton>(&dialog, "start")->isEnabled());
}

TEST(OperationDialogTest, ShowsTheResult)
{
    SimulatedComputer computer;
    OperationDialog dialog(*computer.model, sampleDrive(), BenchmarkRequest{});
    dialog.show();
    click(&dialog, "start");
    ASSERT_TRUE(QTest::qWaitFor([&] { return dialog.succeeded(); }, 10000));
    EXPECT_TRUE(child<QPlainTextEdit>(&dialog, "details")->toPlainText().contains("150.0 MB per second"))
        << child<QPlainTextEdit>(&dialog, "details")->toPlainText().toStdString();
    EXPECT_TRUE(child<QPushButton>(&dialog, "saveReport")->isVisible());
}

TEST(OperationDialogTest, ShowsTheFailure)
{
    SimulatedComputer computer("failure");
    OperationDialog dialog(*computer.model, sampleDrive(), BenchmarkRequest{});
    dialog.show();
    click(&dialog, "start");
    EXPECT_TRUE(QTest::qWaitFor([&] { return child<QLabel>(&dialog, "status")->text() == "Writing failed."; }, 10000));
    EXPECT_FALSE(dialog.succeeded());
}

TEST(OperationDialogTest, ClosingCancelsAndWaits)
{
    SimulatedComputer computer("wait");
    OperationDialog dialog(*computer.model, sampleDrive(), BenchmarkRequest{});
    dialog.show();
    click(&dialog, "start");
    QTest::qWait(300);
    dialog.reject();
    EXPECT_TRUE(dialog.isVisible()); // Until the helper has released the drive.
    EXPECT_TRUE(QTest::qWaitFor([&] { return child<QLabel>(&dialog, "status")->text().contains("cancelled"); }, 10000));
    QTest::qWait(100);
    dialog.reject();
    EXPECT_FALSE(dialog.isVisible());
}

TEST(LayoutDialogTest, OnePartition)
{
    LayoutDialog dialog(sampleDrive(), nullptr);
    child<QComboBox>(&dialog, "filesystem")->setCurrentIndex(child<QComboBox>(&dialog, "filesystem")->findData("ext4"));
    child<QLineEdit>(&dialog, "label")->setText("backup");
    click(&dialog, "next");
    EXPECT_EQ(dialog.result(), QDialog::Accepted);
    ASSERT_EQ(dialog.layoutRequest().partitions.size(), 1);
    EXPECT_EQ(dialog.layoutRequest().partitions[0].filesystem, "ext4");
    EXPECT_EQ(dialog.layoutRequest().partitions[0].label, "backup");
}

TEST(LayoutDialogTest, InvalidValuesKeepTheDialogOpen)
{
    LayoutDialog dialog(sampleDrive(), nullptr);
    dialog.show();
    child<QLineEdit>(&dialog, "label")->setText(QString(200, 'x'));
    click(&dialog, "next");
    EXPECT_TRUE(dialog.isVisible());
    EXPECT_FALSE(child<QLabel>(&dialog, "errorText")->text().isEmpty());
}

TEST(PartitionEditorTest, EveryFilesystemWithItsDefaultValues)
{
    PartitionEditor editor(0);
    auto* box = child<QComboBox>(&editor, "filesystem");
    for (int i = 0; i < box->count(); ++i) {
        box->setCurrentIndex(i);
        const auto spec = editor.specification();
        EXPECT_TRUE(spec) << box->currentText().toStdString() << ": " << why(spec);
    }
}

TEST(EncryptionEditorTest, ChecksThePassphrases)
{
    EncryptionEditor editor;
    EXPECT_FALSE(editor.options()->isEnabled());
    editor.setKind(EncryptionOptions::Kind::Luks2);
    child<QLineEdit>(&editor, "passphrase")->setText("violet ridge 47 tractor");
    EXPECT_FALSE(editor.options());
    child<QLineEdit>(&editor, "passphraseAgain")->setText("violet ridge 47 tractor");
    child<QCheckBox>(&editor, "recovery")->setChecked(true);
    const auto options = editor.options();
    ASSERT_TRUE(options) << why(options);
    EXPECT_EQ(options->passphrase.reveal(), "violet ridge 47 tractor");
    EXPECT_EQ(QString::fromUtf8(options->recoveryKey.reveal()), child<QLineEdit>(&editor, "recoveryKey")->text());
    editor.setKind(EncryptionOptions::Kind::VeraCrypt);
    EXPECT_TRUE(editor.options()->recoveryKey.isEmpty());
}

TEST(EraseDialogTest, RecommendsTheEncryption)
{
    EraseDialog dialog(nullptr);
    QString text;
    for (const auto* label : dialog.findChildren<QLabel*>()) {
        text += label->text();
    }
    EXPECT_TRUE(text.contains("https://ssd.eff.org"));
    auto* profile = child<QComboBox>(&dialog, "profile");
    profile->setCurrentIndex(profile->findData(static_cast<int>(EraseProfile::Maximum)));
    EXPECT_EQ(dialog.request().profile, EraseProfile::Maximum);
    EXPECT_TRUE(dialog.request().verify);
}

TEST(PassphraseDialogTest, Actions)
{
    PassphraseDialog dialog(2, nullptr);
    child<QLineEdit>(&dialog, "currentPassphrase")->setText("the current passphrase");
    child<QLineEdit>(&dialog, "newPassphrase")->setText("violet ridge 47 tractor");
    click(&dialog, "next");
    EXPECT_NE(dialog.result(), QDialog::Accepted);
    child<QLineEdit>(&dialog, "newPassphraseAgain")->setText("violet ridge 47 tractor");
    click(&dialog, "next");
    EXPECT_EQ(dialog.result(), QDialog::Accepted);
    EXPECT_EQ(dialog.request().number, 2);
}

TEST(BootPageTest, RefusesAFileThatIsNotASystem)
{
    SimulatedComputer computer;
    BootPage page(*computer.model);
    EXPECT_FALSE(child<QPushButton>(&page, "create")->isEnabled());
    writeFile(computer.directory.filePath("notes.txt"), QByteArray(5000, 'n'));
    page.setImage(computer.directory.filePath("notes.txt"));
    EXPECT_TRUE(
        QTest::qWaitFor([&] { return !child<QLabel>(&page, "imageInformation")->text().startsWith("Reading"); }));
    EXPECT_FALSE(child<QPushButton>(&page, "create")->isEnabled());
}

TEST(BootPageTest, AcceptsADiskImage)
{
    SimulatedComputer computer;
    BootPage page(*computer.model);
    QByteArray disk(1 << 20, '\0');
    disk[446 + 4] = 0x0c;
    disk[446 + 8] = 0x08;
    disk[446 + 12] = 0x10;
    disk[510] = 0x55;
    disk[511] = static_cast<char>(0xaa);
    writeFile(computer.directory.filePath("disk.img"), disk);
    page.setImage(computer.directory.filePath("disk.img"));
    EXPECT_TRUE(QTest::qWaitFor([&] { return child<QPushButton>(&page, "create")->isEnabled(); }))
        << child<QLabel>(&page, "imageInformation")->text().toStdString();
}

TEST(CameraPageTest, PreviewsAndStopsWhenHidden)
{
    SimulatedComputer computer;
    CameraPage page(*computer.model);
    page.show();
    EXPECT_EQ(child<QComboBox>(&page, "formats")->count(), 2);
    EXPECT_EQ(child<QComboBox>(&page, "sizes")->itemText(0), "1920 × 1080");
    child<QComboBox>(&page, "formats")->setCurrentIndex(1);
    EXPECT_EQ(child<QComboBox>(&page, "sizes")->currentText(), "640 × 480");
    EXPECT_EQ(child<QComboBox>(&page, "microphone")->currentData().toString(), "C920");
    click(&page, "startPreview");
    auto* preview = page.findChild<PreviewView*>();
    EXPECT_TRUE(QTest::qWaitFor([&] { return preview->image().size() == QSize(640, 480); }));
    EXPECT_EQ(child<QPushButton>(&page, "startPreview")->text(), "Stop the preview");
    page.hide();
    EXPECT_EQ(child<QPushButton>(&page, "startPreview")->text(), "Start the preview");
}

TEST(AudioPageTest, RecordsThenPlays)
{
    SimulatedComputer computer;
    computer.runner.onRun([](const ProcessRequest& request) {
        if (request.program == "arecord") { // The recording is a tone.
            ASSERT_TRUE(writePrivateFile(request.arguments.last(), createTone(440, 1, 0)));
        }
    });
    AudioPage page(*computer.model);
    EXPECT_FALSE(child<QPushButton>(&page, "play")->isEnabled());
    click(&page, "record");
    EXPECT_TRUE(QTest::qWaitFor([&] { return child<QPushButton>(&page, "play")->isEnabled(); }));
    EXPECT_TRUE(child<QLabel>(&page, "audioStatus")->text().contains("works"))
        << child<QLabel>(&page, "audioStatus")->text().toStdString();
    click(&page, "play");
    EXPECT_TRUE(QTest::qWaitFor([&] { return computer.runner.lines().join('\n').contains("aplay"); }));
}

TEST(PrintScanPageTest, PrintsAndScans)
{
    SimulatedComputer computer;
    computer.runner.answer("lpstat -v", "device for Laser: usb://HP/Laser\n");
    computer.runner.answer("lpstat -p", "printer Laser is idle.\n");
    computer.runner.answer("lp ", "request id is Laser-12 (1 file(s))\n");
    PrintScanPage page(*computer.model);
    click(&page, "searchPrinters");
    EXPECT_TRUE(QTest::qWaitFor([&] { return child<QPushButton>(&page, "printTest")->isEnabled(); }));
    click(&page, "printTest");
    EXPECT_TRUE(QTest::qWaitFor([&] { return computer.runner.lines().join('\n').contains("lp -d Laser"); }))
        << computer.runner.lines().join('\n').toStdString();
}

TEST(PhonePageTest, ShowsATelephone)
{
    SimulatedComputer computer;
    computer.runner.answer("adb devices", "List of devices attached\nS1 device model:Pixel_8\n");
    computer.runner.answer("adb -s S1 shell getprop", "[ro.product.model]: [Pixel 8]\n");
    PhonePage page(*computer.model);
    click(&page, "searchPhones");
    EXPECT_TRUE(QTest::qWaitFor([&] { return child<QTreeWidget>(&page, "phoneDetails")->topLevelItemCount() > 0; }));
    EXPECT_TRUE(child<QPushButton>(&page, "screenshot")->isEnabled());
}

TEST(InputTesterTest, ShowsKeysAndButtons)
{
    InputTester tester;
    tester.show();
    QTest::keyClick(&tester, Qt::Key_A);
    EXPECT_TRUE(tester.text().contains("key A")) << tester.text().toStdString();
    QTest::mouseClick(&tester, Qt::RightButton);
    EXPECT_TRUE(tester.text().contains("right"));
}

TEST(SerialPageTest, ListsTheUsbPorts)
{
    const QTemporaryDir directory;
    writeFile(directory.filePath("ttyUSB0"), {});
    writeFile(directory.filePath("ttyS0"), {});
    EXPECT_EQ(SerialPage::ports(directory.path()), QStringList{directory.filePath("ttyUSB0")});
}

TEST(ForensicsPageTest, SearchesAndMapsAnImage)
{
    SimulatedComputer computer;
    ForensicsPage page(*computer.model);
    page.show();
    writeFile(computer.directory.filePath("evidence.img"),
              QByteArray(100'000, '\0') + "contact: john@example.org" + QByteArray(5000, '\0'));
    page.setSource(computer.directory.filePath("evidence.img"));
    auto* tabs = child<QTabWidget>(&page, "forensicTabs");
    auto* preset = child<QComboBox>(&page, "preset");
    preset->setCurrentIndex(preset->findData("email"));
    click(&page, "search");
    auto* matches = child<QTreeWidget>(&page, "matches");
    ASSERT_TRUE(QTest::qWaitFor([&] { return matches->topLevelItemCount() == 1; }));
    EXPECT_EQ(matches->topLevelItem(0)->text(1), "john@example.org");
    ASSERT_TRUE(QTest::qWaitFor([&] { return tabs->isEnabled(); }));
    click(&page, "map");
    EXPECT_TRUE(QTest::qWaitFor([&] { return child<QLabel>(&page, "mapText")->text().contains("contains data"); }));
}

TEST(ForensicsPageTest, DecodesAFile)
{
    SimulatedComputer computer;
    ForensicsPage page(*computer.model);
    const auto path = computer.directory.filePath("a.png");
    ASSERT_TRUE(QImage(30, 20, QImage::Format_RGB32).save(path));
    page.setSource(path);
    click(&page, "analyze");
    auto* fields = child<QTreeWidget>(&page, "fields");
    EXPECT_TRUE(QTest::qWaitFor([&] { return fields->topLevelItemCount() == 1; }));
    EXPECT_TRUE(child<QPlainTextEdit>(&page, "bytes")->toPlainText().contains("89 50 4e 47"));
}

TEST(ForensicsPageTest, AMissingFileIsAMessage)
{
    SimulatedComputer computer;
    ForensicsPage page(*computer.model);
    page.setSource("/nonexistent");
    click(&page, "findVolumes");
    EXPECT_TRUE(
        QTest::qWaitFor([&] { return child<QLabel>(&page, "forensicStatus")->text().contains("/nonexistent"); }));
}

TEST(SecurityPageTest, ShowsFindingsAndHistory)
{
    SimulatedComputer computer;
    SecurityPage page(*computer.model);
    computer.usb.list << device("3-7", 0x1234, 0x5678, "Suspicious",
                                {interface(8, 6, 0x50, "usb-storage"), interface(3, 1, 1, "usbhid", 1)});
    computer.refresh();
    auto* findings = child<QTreeWidget>(&page, "findings");
    ASSERT_GT(findings->topLevelItemCount(), 0);
    EXPECT_TRUE(findings->topLevelItem(0)->text(0).contains("keyboard")); // The most severe is first.
    EXPECT_EQ(child<QTreeWidget>(&page, "events")->topLevelItemCount(), 1);
    EXPECT_GT(child<QTreeWidget>(&page, "dependencies")->topLevelItemCount(), 20);
}

TEST(SettingsPageTest, SavesTheChoices)
{
    const FakeRunner runner;
    SettingsPage page(runner);
    QSignalSpy spy(&page, &SettingsPage::languageChanged);
    auto* language = child<QComboBox>(&page, "language");
    EXPECT_EQ(language->count(), 12);
    const int french = language->findData("fr");
    language->setCurrentIndex(french);
    emit language->activated(french);
    EXPECT_EQ(QSettings().value("language").toString(), "fr");
    EXPECT_EQ(spy.size(), 1);
}

TEST(SettingsPageTest, SelectsTheFileManager)
{
    FakeRunner runner;
    runner.setMissing({"dolphin"});
    FileManagers::select({});
    {
        SettingsPage page(runner);
        auto* choice = child<QComboBox>(&page, "fileManager");
        EXPECT_EQ(choice->currentIndex(), 0);
        EXPECT_EQ(choice->findData("dolphin"), -1);
        const int nautilus = choice->findData("nautilus");
        ASSERT_GT(nautilus, 0);
        choice->setCurrentIndex(nautilus);
        emit choice->activated(nautilus);
        EXPECT_EQ(FileManagers::selected(), "nautilus");
    }
    FileManagers::select("/opt/tools/my-manager");
    SettingsPage page(runner);
    EXPECT_EQ(child<QComboBox>(&page, "fileManager")->currentText(), "my-manager");
    FileManagers::select({});
}

TEST(AboutDialogTest, ShowsTheLicenseAndTheRepository)
{
    AboutDialog dialog;
    EXPECT_TRUE(child<QLabel>(&dialog, "homepage")->text().contains("https://github.com/thierryg/usb-swiss-knife"));
    EXPECT_FALSE(child<QLabel>(&dialog, "logo")->pixmap(Qt::ReturnByValue).isNull());
    const auto license = child<QPlainTextEdit>(&dialog, "license")->toPlainText();
    EXPECT_TRUE(license.startsWith("MIT License"));
    EXPECT_TRUE(license.contains("WITHOUT WARRANTY OF ANY KIND"));
}

TEST(AboutDialogTest, OpensFromTheSidebar)
{
    SimulatedComputer computer;
    MainWindow window(*computer.model);
    window.show();
    bool shown = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<AboutDialog*>();
        shown = dialog != nullptr && dialog->isVisible();
        if (shown) {
            child<QPushButton>(dialog, "close")->click();
        }
    });
    child<QToolButton>(&window, "about")->click();
    EXPECT_TRUE(shown);
    EXPECT_EQ(window.findChild<AboutDialog*>(), nullptr);
}

TEST(LanguagesTest, EveryLanguageBuildsTheWindow)
{
    SimulatedComputer computer;
    for (const auto& language : Languages::all()) {
        Languages::apply(language.code);
        EXPECT_EQ(Languages::current(), language.code);
        MainWindow window(*computer.model);
        window.show();
        QTest::qWait(1);
        if (language.code != "en") {
            EXPECT_NE(QCoreApplication::translate("Core", "Enter the passphrase."), "Enter the passphrase.")
                << language.code.toStdString();
        }
        EXPECT_LE(window.minimumSizeHint().width(), 700) << language.code.toStdString();
    }
    Languages::apply("en");
}

TEST(ThemeTest, DarkAndLight)
{
    Theme::apply(*qApp, ThemeMode::Dark);
    EXPECT_TRUE(Theme::isDark());
    EXPECT_GT(Theme::colors().text.lightness(), Theme::colors().window.lightness());
    Theme::apply(*qApp, ThemeMode::Light);
    EXPECT_FALSE(Theme::isDark());
}

TEST(SingleInstanceTest, TheSecondStartActivatesTheFirst)
{
    const auto name = QString("usk-test-%1").arg(QCoreApplication::applicationPid());
    SingleInstance first(name);
    ASSERT_TRUE(first.acquire(true));
    QSignalSpy spy(&first, &SingleInstance::activationRequested);
    SingleInstance second(name);
    EXPECT_FALSE(second.acquire(true));
    EXPECT_TRUE(spy.wait(2000));
}

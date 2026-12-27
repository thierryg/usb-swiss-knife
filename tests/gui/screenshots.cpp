/// @file screenshots.cpp
/// Creates the images of the documentation with a simulated computer: screenshots DIRECTORY
#include "gui/Setup.h"
#include "gui/dialogs/AboutDialog.h"

#include "core/common/FileSystem.h"
#include "gui/Languages.h"
#include "gui/MainWindow.h"
#include "gui/Theme.h"
#include "gui/dialogs/OperationDialog.h"
#include "gui/dialogs/StorageDialogs.h"
#include "gui/pages/DevicesPage.h"
#include "gui/pages/ForensicsPage.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTreeWidget>

using namespace usk;

namespace {

QString g_directory;

void save(QWidget& widget, const QString& name)
{
    widget.show();
    QTest::qWait(150);
    if (!widget.grab().save(g_directory + '/' + name + ".png")) {
        qFatal("Cannot write %s", qPrintable(name));
    }
}

} // namespace

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    QApplication::setApplicationName("usb-swiss-knife-screenshots");
    ::testing::InitGoogleMock(&argc, argv);
    g_directory = argc > 1 ? argv[1] : "docs/images";
    const QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    Languages::apply("en");
    Theme::apply(application, ThemeMode::Light);
    SimulatedComputer computer;
    computer.runner.onRun([](const ProcessRequest& request) {
        if (request.program == "arecord") {
            (void)writePrivateFile(request.arguments.last(), createTone(3, 2, 0));
        }
    });

    {
        MainWindow window(*computer.model);
        window.resize(1180, 800);
        window.show();
        static_cast<DevicesPage*>(window.page("devices"))->select("3-2.2");
        QTest::qWait(300);
        for (const auto& id : window.pageIds()) {
            window.showPage(id);
            if (id == "camera") {
                window.findChild<QPushButton*>("startPreview")->click();
                QTest::qWait(1200);
            } else if (id == "audio") {
                window.page(id)->findChild<QPushButton*>("record")->click();
                QTest::qWait(300);
            } else if (id == "scan") {
                QImage picture(640, 480, QImage::Format_RGB32);
                picture.fill(Qt::darkCyan);
                const auto path = computer.directory.filePath("photo.jpg");
                picture.save(path);
                auto* page = static_cast<ForensicsPage*>(window.page(id));
                page->setSource(path);
                page->findChild<QTabWidget*>()->setCurrentIndex(4);
                page->findChild<QPushButton*>("analyze")->click();
                QTest::qWait(300);
            }
            save(window, id == "scan" ? "recovery" : id);
        }
        Theme::apply(application, ThemeMode::Dark);
        window.showPage("storage");
        save(window, "storage-dark");
        Theme::apply(application, ThemeMode::Light);
        window.showPage("devices");
        window.resize(520, 700);
        save(window, "devices-narrow");
    }
    {
        LayoutDialog dialog(sampleDrive(), nullptr);
        dialog.findChild<QComboBox*>("filesystem")->setCurrentIndex(3);
        dialog.findChild<QComboBox*>("encryptionKind")->setCurrentIndex(1);
        dialog.findChild<QLineEdit*>("passphrase")->setText("violet ridge 47 tractor");
        dialog.findChild<QLineEdit*>("passphraseAgain")->setText("violet ridge 47 tractor");
        dialog.findChild<QCheckBox*>("advanced")->setChecked(true);
        dialog.resize(640, 1000);
        save(dialog, "format");
    }
    {
        EraseDialog dialog(nullptr);
        save(dialog, "erase");
    }
    {
        AboutDialog dialog;
        save(dialog, "about");
    }
    {
        OperationDialog dialog(*computer.model, sampleDrive(), EraseRequest{EraseProfile::Maximum, true, true});
        save(dialog, "confirmation");
    }
    for (const auto& language : Languages::all()) {
        if (language.code != "en") {
            Languages::apply(language.code);
            MainWindow window(*computer.model);
            window.resize(1180, 800);
            window.showPage("storage");
            save(window, "storage-" + language.code);
        }
    }
    QThreadPool::globalInstance()->waitForDone();
    return 0;
}

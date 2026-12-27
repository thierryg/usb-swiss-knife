/// @file main.cpp
/// Entry point of the graphical application (Composition Root).
#include "core/common/ProcessRunner.h"
#include "core/media/V4l2Camera.h"
#include "core/storage/BlockInventory.h"
#include "core/usb/UsbInventory.h"
#include "core/usb/UsbMonitor.h"
#include "gui/AppModel.h"
#include "gui/Languages.h"
#include "gui/MainWindow.h"
#include "gui/SingleInstance.h"
#include "gui/Theme.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>

#include <functional>
#include <memory>

#include <unistd.h>

using namespace usk;

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    QApplication::setApplicationName("usb-swiss-knife");
    QApplication::setApplicationDisplayName("USB Swiss Knife");
    QApplication::setOrganizationName("usb-swiss-knife");
    QApplication::setApplicationVersion(USK_VERSION);
    QApplication::setDesktopFileName("usb-swiss-knife");

    QCommandLineParser parser;
    parser.setApplicationDescription("Toolbox for USB devices.");
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption page("page",
                                  "Open a page: devices, storage, boot, scan, camera, audio, printer, "
                                  "phone, serial, security or settings.",
                                  "name");
    parser.addOption(page);
    parser.process(application);

    if (::geteuid() == 0) {
        qCritical("The interface must not run as root: it asks for a password when it is necessary.");
        return 1;
    }
    SingleInstance instance(QString("usb-swiss-knife-linux-%1").arg(::getuid()));
    if (!instance.acquire(true)) {
        return 0;
    }
    Theme::apply(application, Theme::savedMode());
    Languages::apply(QSettings().value("language", "en").toString());
    QApplication::setWindowIcon(QIcon(":/usb-swiss-knife/icons/usb-swiss-knife.svg"));

    const SystemProcessRunner runner;
    const SysfsUsbInventory usb;
    const LsblkInventory blocks(runner);
    const V4l2Provider cameras;
    AppModel model({runner, usb, blocks, cameras, AudioInventory(),
                    QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/history.json"});
    UsbMonitor monitor;
    QObject::connect(&monitor, &UsbMonitor::changed, &model, &AppModel::refresh);

    // The texts are chosen when a window is created, so another language needs a new window.
    std::unique_ptr<MainWindow> window;
    const std::function<void()> createWindow = [&] {
        window = std::make_unique<MainWindow>(model);
        QObject::connect(window.get(), &MainWindow::themeChanged, &application,
                         [&application] { Theme::apply(application, Theme::savedMode()); });
        QObject::connect(
            window.get(), &MainWindow::languageChanged, &application,
            [&] {
                Languages::apply(QSettings().value("language").toString());
                createWindow();
                window->showPage("settings");
                window->present();
            },
            Qt::QueuedConnection); // The previous window must not be on the stack.
    };
    createWindow();
    QObject::connect(&instance, &SingleInstance::activationRequested, &application, [&] { window->present(); });
    if (parser.isSet(page)) {
        window->showPage(parser.value(page));
    }
    window->present();
    model.refresh();

    const int code = QApplication::exec();
    window.reset();                               // Cancels the tasks of the pages.
    QThreadPool::globalInstance()->waitForDone(); // They use the services above.
    return code;
}

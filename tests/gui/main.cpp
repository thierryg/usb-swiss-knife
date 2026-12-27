#include <gmock/gmock.h>

#include "gui/Languages.h"
#include "gui/Theme.h"

#include <QApplication>
#include <QLocale>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThreadPool>

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    QApplication::setApplicationName("usb-swiss-knife-tests");
    const QTemporaryDir settings; // The settings of the user are never read or written.
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    usk::Languages::apply("en");
    usk::Theme::apply(application, usk::ThemeMode::Light);
    ::testing::InitGoogleMock(&argc, argv);
    const int code = RUN_ALL_TESTS();
    QThreadPool::globalInstance()->waitForDone();
    return code;
}

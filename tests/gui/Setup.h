/// @file Setup.h
/// Computer simulated for the interface.
#pragma once

#include "gui/AppModel.h"
#include "support/Fakes.h"

#include <QSignalSpy>
#include <QTest>
#include <QThreadPool>

namespace usk {

struct SimulatedComputer
{
    QTemporaryDir directory;
    FakeRunner runner;
    FakeUsbInventory usb;
    FakeBlockInventory blocks;
    FakeCameraProvider cameras;
    QList<QStringList> launched; ///< Programs that the interface started, with their arguments.
    std::unique_ptr<AppModel> model;

    explicit SimulatedComputer(const QString& helperMode = "success")
    {
        usb.list = sampleDevices();
        blocks.list = {sampleDrive()};
        cameras.list = sampleCameras();
        writeFile(directory.filePath("proc/asound/card1/id"), "LINK\n");
        writeFile(directory.filePath("proc/asound/card3/id"), "C920\n");
        writeFile(directory.filePath("proc/asound/card1/stream0"),
                  "Jabra EVOLVE LINK at usb-0000:00:14.0-7, full speed : USB Audio\n\nPlayback:\n  Interface 2\n    "
                  "Altset 1\n    Format: S16_LE\n    Channels: 2\n    Rates: 44100, 48000\n"
                  "\nCapture:\n  Interface 1\n    Altset 1\n    Format: S16_LE\n    Channels: 1\n    Rates: 16000\n");
        writeFile(directory.filePath("proc/asound/card3/stream0"),
                  "HD Pro Webcam C920 at usb-0000:00:14.0-2.2, high speed : USB Audio\n\nCapture:\n  Interface 3\n    "
                  "Altset 1\n    Format: S16_LE\n    Channels: 2\n    Rates: 16000, 32000\n");
        const auto card = directory.filePath("sys/devices/usb3/3-2/3-2.2/3-2.2:1.2/sound/card3");
        writeFile(card + "/number", "3");
        QFile::link(directory.filePath("sys/devices/usb3/3-2/3-2.2/3-2.2:1.2"), card + "/device");
        QDir().mkpath(directory.filePath("sys/class/sound"));
        QFile::link(card, directory.filePath("sys/class/sound/card3"));
        model =
            std::make_unique<AppModel>(Services{runner,
                                                usb,
                                                blocks,
                                                cameras,
                                                AudioInventory(directory.filePath("proc"), directory.filePath("sys")),
                                                directory.filePath("history.json"),
                                                {"python3", USK_FAKE_HELPER, helperMode},
                                                {directory.filePath("rules.d")},
                                                [this](const QString& program, const QStringList& arguments) {
                                                    launched << (QStringList{program} + arguments);
                                                    return true;
                                                }});
        refresh();
    }
    ~SimulatedComputer() { QThreadPool::globalInstance()->waitForDone(); }
    void refresh() const
    {
        QSignalSpy spy(model.get(), &AppModel::changed);
        model->refresh();
        EXPECT_TRUE(spy.wait(5000));
    }
};

} // namespace usk

/// @file RecorderPanel.h
/// Test of a microphone and of loudspeakers.
#pragma once

#include "gui/AppModel.h"
#include "gui/Async.h"

#include <QTemporaryDir>
#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;

namespace usk {

class WaveformView;

/// Records a few seconds, shows the level and the curve, then plays them.
class RecorderPanel final : public QWidget
{
    Q_OBJECT

public:
    explicit RecorderPanel(AppModel& model, QWidget* parent = nullptr);
    ~RecorderPanel() override;

    /// Selects the sound card of a device, such as the microphone of a camera.
    /// Returns false when the device has none.
    bool selectDevice(const QString& usbId);

private:
    void reload();
    void record();
    void play(const QString& file);
    void playTone(int channel);
    void showRecording();
    void setBusy(bool busy);
    [[nodiscard]] QString recordingFile() const { return m_directory.filePath("recording.wav"); }

    AppModel& m_model;
    QTemporaryDir m_directory; ///< Private, and deleted with the panel.
    QList<AudioCard> m_cards;
    CancelFlag m_cancel{createCancelFlag()};
    bool m_recorded{false};
    QComboBox* m_input;
    QComboBox* m_output;
    QSpinBox* m_seconds;
    QPushButton* m_record;
    QPushButton* m_play;
    QPushButton* m_save;
    QPushButton* m_left;
    QPushButton* m_right;
    QPushButton* m_stop;
    QLabel* m_status;
    WaveformView* m_waveform;
};

} // namespace usk

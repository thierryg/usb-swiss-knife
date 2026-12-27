/// @file CameraPage.h
#pragma once

#include "gui/AppModel.h"
#include "gui/widgets/Widgets.h"

#include <QElapsedTimer>
#include <QImage>

#include <memory>

class QSocketNotifier;

namespace usk {

class RecorderPanel;

/// Shows an image with its proportions.
class PreviewView final : public QWidget
{
    Q_OBJECT

public:
    explicit PreviewView(QWidget* parent = nullptr);
    void setImage(const QImage& image);
    [[nodiscard]] const QImage& image() const { return m_image; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QImage m_image;
};

/// Formats, resolutions, preview, settings and microphone of a camera.
class CameraPage final : public ScrollPage
{
    Q_OBJECT

public:
    explicit CameraPage(AppModel& model, QWidget* parent = nullptr);
    ~CameraPage() override;

protected:
    void hideEvent(QHideEvent* event) override;

private:
    void reload();
    void showCamera();
    void showSizes();
    void showRates();
    void showControls();
    void start();
    void stop();
    void readFrame();
    void takePicture();

    AppModel& m_model;
    QList<CameraInfo> m_infos;
    std::unique_ptr<ICamera> m_camera;
    std::unique_ptr<QSocketNotifier> m_notifier;
    QElapsedTimer m_clock;
    int m_frames{0};
    QComboBox* m_cameras;
    QComboBox* m_formats;
    QComboBox* m_sizes;
    QComboBox* m_rates;
    PreviewView* m_preview;
    QLabel* m_status;
    QPushButton* m_start;
    QPushButton* m_picture;
    QWidget* m_controls;
    QLabel* m_microphone;
    RecorderPanel* m_recorder;
};

} // namespace usk

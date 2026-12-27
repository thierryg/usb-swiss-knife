#include "gui/pages/CameraPage.h"

#include "gui/Theme.h"
#include "gui/widgets/RecorderPanel.h"

#include <QCheckBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QPainter>
#include <QSlider>
#include <QSocketNotifier>

namespace usk {

PreviewView::PreviewView(QWidget* parent) : QWidget(parent)
{
    setMinimumHeight(320);
    setAccessibleName(tr("Preview"));
}

void PreviewView::setImage(const QImage& image)
{
    m_image = image;
    update();
}

void PreviewView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    if (m_image.isNull()) {
        painter.setPen(QColor(0x97a6b4));
        painter.drawText(rect(), Qt::AlignCenter, tr("The preview is stopped."));
        return;
    }
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    QRect target(QPoint(), m_image.size().scaled(size(), Qt::KeepAspectRatio));
    target.moveCenter(rect().center());
    painter.drawImage(target, m_image);
}

CameraPage::CameraPage(AppModel& model, QWidget* parent)
    : ScrollPage(tr("Cameras"), tr("Formats and resolutions, preview, settings and microphone."), parent),
      m_model(model)
{
    auto* card = new Card;
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_cameras = new CalmComboBox;
    m_cameras->setObjectName("cameras");
    m_formats = new CalmComboBox;
    m_formats->setObjectName("formats");
    m_sizes = new CalmComboBox;
    m_sizes->setObjectName("sizes");
    m_rates = new CalmComboBox;
    m_rates->setObjectName("rates");
    form->addRow(tr("Camera"), m_cameras);
    form->addRow(tr("Format"), m_formats);
    form->addRow(tr("Resolution"), m_sizes);
    form->addRow(tr("Images per second"), m_rates);
    card->body()->addLayout(form);
    m_start = primaryButton(tr("Start the preview"));
    m_start->setObjectName("startPreview");
    m_picture = new QPushButton(tr("Save a picture…"));
    card->body()->addWidget(buttonRow({m_start, m_picture}));
    m_preview = new PreviewView;
    card->body()->addWidget(m_preview);
    m_status = mutedLabel({});
    m_status->setObjectName("cameraStatus");
    card->body()->addWidget(m_status);
    body()->addWidget(card);

    auto* settings = new Card(tr("Settings of the camera"));
    m_controls = new QWidget;
    new QFormLayout(m_controls);
    m_controls->layout()->setContentsMargins(0, 0, 0, 0);
    settings->body()->addWidget(m_controls);
    body()->addWidget(settings);

    auto* audio = new Card(tr("Microphone"));
    m_microphone = mutedLabel({});
    audio->body()->addWidget(m_microphone);
    m_recorder = new RecorderPanel(model);
    audio->body()->addWidget(m_recorder);
    body()->addWidget(audio);
    body()->addStretch();

    connect(m_cameras, &QComboBox::currentIndexChanged, this, &CameraPage::showCamera);
    connect(m_formats, &QComboBox::currentIndexChanged, this, &CameraPage::showSizes);
    connect(m_sizes, &QComboBox::currentIndexChanged, this, &CameraPage::showRates);
    connect(m_rates, &QComboBox::currentIndexChanged, this, [this] {
        if (m_notifier) { // Another mode during the preview.
            stop();
            start();
        }
    });
    connect(m_start, &QPushButton::clicked, this, [this] { m_notifier ? stop() : start(); });
    connect(m_picture, &QPushButton::clicked, this, &CameraPage::takePicture);
    connect(&model, &AppModel::changed, this, &CameraPage::reload);
    reload();
}

CameraPage::~CameraPage() = default;

void CameraPage::reload()
{
    const auto cameras = m_model.services().cameras.cameras();
    QStringList before;
    QStringList after;
    for (const auto& info : std::as_const(m_infos)) {
        before << info.node + info.usbId;
    }
    for (const auto& info : cameras) {
        after << info.node + info.usbId;
    }
    if (before == after && m_cameras->count() > 0) {
        return; // Another device changed: the preview continues.
    }
    stop();
    m_infos = cameras;
    m_cameras->clear();
    for (const auto& info : std::as_const(m_infos)) {
        m_cameras->addItem(QString("%1 (%2)").arg(info.name, info.node));
    }
    if (m_infos.isEmpty()) {
        m_cameras->addItem(tr("No camera is connected"));
        m_status->clear();
    }
    showCamera();
}

void CameraPage::showCamera()
{
    stop();
    m_camera.reset();
    const auto info = m_infos.value(m_cameras->currentIndex());
    const bool ready = !info.node.isEmpty();
    m_start->setEnabled(ready);
    m_formats->clear();
    for (const auto& format : info.formats) {
        m_formats->addItem(QString("%1 – %2").arg(format.code(), format.description));
    }
    showSizes();
    if (ready) {
        auto camera = m_model.services().cameras.open(info.node);
        if (camera) {
            m_camera = std::move(*camera);
        } else {
            m_status->setText(camera.error().localized());
        }
    }
    showControls();
    m_microphone->setText(!ready                                 ? QString()
                          : m_recorder->selectDevice(info.usbId) ? tr("The microphone of the camera is selected.")
                                                                 : tr("This camera has no microphone."));
}

void CameraPage::showSizes()
{
    const auto format = m_infos.value(m_cameras->currentIndex()).formats.value(m_formats->currentIndex());
    m_sizes->clear();
    for (const auto& size : format.sizes) {
        m_sizes->addItem(size.text());
    }
    showRates();
}

void CameraPage::showRates()
{
    const auto format = m_infos.value(m_cameras->currentIndex()).formats.value(m_formats->currentIndex());
    m_rates->clear();
    for (const double rate : format.sizes.value(m_sizes->currentIndex()).rates) {
        m_rates->addItem(QString::number(rate, 'g', 4), rate);
    }
}

void CameraPage::showControls()
{
    auto* form = static_cast<QFormLayout*>(m_controls->layout());
    while (form->rowCount() > 0) {
        form->removeRow(0);
    }
    if (!m_camera) {
        return;
    }
    for (const auto& control : m_camera->controls()) {
        const auto apply = [this, id = control.id](int value) {
            if (!m_camera) {
                return;
            }
            if (const auto status = m_camera->setControl(id, value); !status) {
                m_status->setText(status.error().localized());
            }
        };
        QWidget* field = nullptr;
        if (control.kind == CameraControl::Kind::Boolean) {
            auto* box = new QCheckBox;
            box->setChecked(control.value != 0);
            connect(box, &QCheckBox::toggled, this, [apply](bool on) { apply(on ? 1 : 0); });
            field = box;
        } else if (control.kind == CameraControl::Kind::Menu) {
            auto* box = new CalmComboBox;
            for (const auto& item : control.items) {
                box->addItem(item.text, item.value);
            }
            box->setCurrentIndex(box->findData(control.value));
            connect(box, &QComboBox::currentIndexChanged, this, [apply, box] { apply(box->currentData().toInt()); });
            field = box;
        } else {
            auto* slider = new QSlider(Qt::Horizontal);
            slider->setRange(control.minimum, control.maximum);
            slider->setSingleStep(std::max(1, control.step));
            slider->setValue(control.value);
            slider->setToolTip(QString::number(control.value));
            connect(slider, &QSlider::valueChanged, this, [apply, slider](int value) {
                slider->setToolTip(QString::number(value));
                apply(value);
            });
            field = slider;
        }
        field->setEnabled(!control.inactive);
        form->addRow(control.name, field); // The names come from the driver.
    }
    if (form->rowCount() == 0) {
        form->addRow(mutedLabel(tr("This camera has no setting.")));
    }
}

void CameraPage::start()
{
    const auto format = m_infos.value(m_cameras->currentIndex()).formats.value(m_formats->currentIndex());
    const auto size = format.sizes.value(m_sizes->currentIndex());
    if (!m_camera || size.width == 0) {
        return;
    }
    if (!format.isPreviewable()) {
        m_status->setText(tr("This format has no preview. Choose another one."));
        return;
    }
    if (const auto status = m_camera->start(format.fourcc, size.width, size.height, m_rates->currentData().toDouble());
        !status) {
        m_status->setText(status.error().localized());
        return;
    }
    m_frames = 0;
    m_clock.start();
    m_notifier = std::make_unique<QSocketNotifier>(m_camera->descriptor(), QSocketNotifier::Read);
    connect(m_notifier.get(), &QSocketNotifier::activated, this, &CameraPage::readFrame);
    m_start->setText(tr("Stop the preview"));
    m_status->setText(tr("Waiting for the first image…"));
}

void CameraPage::stop()
{
    if (m_notifier) {
        m_notifier->setEnabled(false);       // The descriptor can be closed before the deletion.
        m_notifier.release()->deleteLater(); // This function can be called by its signal.
    }
    if (m_camera) {
        m_camera->stop();
    }
    m_start->setText(tr("Start the preview"));
    m_picture->setEnabled(!m_preview->image().isNull());
}

void CameraPage::readFrame()
{
    if (!m_camera || !m_notifier) {
        return;
    }
    const auto image = m_camera->frame();
    if (!image) {
        m_notifier->setEnabled(false);
        stop();
        m_status->setText(image.error().localized());
        return;
    }
    if (image->isNull()) {
        return; // Damaged image: frequent at the start of a stream.
    }
    m_preview->setImage(*image);
    m_picture->setEnabled(true);
    ++m_frames;
    if (const auto elapsed = m_clock.elapsed(); elapsed >= 1000) {
        m_status->setText(tr("%1 × %2, %3 images per second")
                              .arg(image->width())
                              .arg(image->height())
                              .arg(1000.0 * m_frames / static_cast<double>(elapsed), 0, 'f', 1));
        m_frames = 0;
        m_clock.restart();
    }
}

void CameraPage::takePicture()
{
    const auto image = m_preview->image(); // The preview continues while the dialog is open.
    const auto path =
        QFileDialog::getSaveFileName(this, tr("Save the picture"), "picture.png", tr("Images (*.png *.jpg)"));
    if (!path.isEmpty() && !image.save(path)) {
        showError(this, {ErrorCode::Io, {USK_TEXT("Cannot create the file %1."), {path}}});
    }
}

void CameraPage::hideEvent(QHideEvent* event)
{
    stop(); // The light of the camera goes out with the page.
    QWidget::hideEvent(event);
}

} // namespace usk

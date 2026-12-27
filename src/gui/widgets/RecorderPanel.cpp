#include "gui/widgets/RecorderPanel.h"

#include "core/common/FileSystem.h"
#include "gui/Theme.h"
#include "gui/widgets/Charts.h"
#include "gui/widgets/Widgets.h"

#include <QFileDialog>
#include <QFormLayout>
#include <QSpinBox>

namespace usk {

RecorderPanel::RecorderPanel(AppModel& model, QWidget* parent) : QWidget(parent), m_model(model)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_input = new CalmComboBox;
    m_input->setObjectName("microphone");
    m_output = new CalmComboBox;
    m_output->setObjectName("loudspeaker");
    m_seconds = new QSpinBox;
    m_seconds->setRange(1, 60);
    m_seconds->setValue(5);
    m_seconds->setSuffix(tr(" s"));
    form->addRow(tr("Microphone"), m_input);
    form->addRow(tr("Loudspeakers"), m_output);
    form->addRow(tr("Duration"), m_seconds);
    layout->addLayout(form);

    m_record = primaryButton(tr("Record"));
    m_record->setObjectName("record");
    m_play = new QPushButton(tr("Play the recording"));
    m_play->setObjectName("play");
    m_save = new QPushButton(tr("Save…"));
    m_left = new QPushButton(tr("Test the left side"));
    m_right = new QPushButton(tr("Test the right side"));
    m_stop = new QPushButton(tr("Stop"));
    layout->addWidget(buttonRow({m_record, m_play, m_save, m_left, m_right, m_stop}));
    m_status = mutedLabel({});
    m_status->setObjectName("audioStatus");
    layout->addWidget(m_status);
    m_waveform = new WaveformView;
    layout->addWidget(m_waveform);

    connect(m_record, &QPushButton::clicked, this, &RecorderPanel::record);
    connect(m_play, &QPushButton::clicked, this, [this] { play(recordingFile()); });
    connect(m_left, &QPushButton::clicked, this, [this] { playTone(0); });
    connect(m_right, &QPushButton::clicked, this, [this] { playTone(1); });
    connect(m_stop, &QPushButton::clicked, this, [this] { *m_cancel = true; });
    connect(m_save, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getSaveFileName(this, tr("Save the recording"), "recording.wav", "WAV (*.wav)");
        if (path.isEmpty()) {
            return;
        }
        if (const auto saved = writePrivateFile(path, readBytes(recordingFile(), 256 << 20)); !saved) {
            showError(this, saved.error());
        }
    });
    connect(&model, &AppModel::changed, this, &RecorderPanel::reload);
    reload();
}

RecorderPanel::~RecorderPanel()
{
    *m_cancel = true;
}

void RecorderPanel::reload()
{
    const auto input = m_input->currentData().toString();
    const auto output = m_output->currentData().toString();
    m_cards = m_model.services().audio.cards();
    m_input->clear();
    m_output->clear();
    m_output->addItem(tr("Default output"), QString());
    for (const auto& card : std::as_const(m_cards)) {
        if (!card.capture.isEmpty()) {
            m_input->addItem(card.name, card.id);
        }
        if (!card.playback.isEmpty()) {
            m_output->addItem(card.name, card.id);
        }
    }
    m_input->setCurrentIndex(std::max(0, m_input->findData(input)));
    m_output->setCurrentIndex(std::max(0, m_output->findData(output)));
    setBusy(false);
}

bool RecorderPanel::selectDevice(const QString& usbId)
{
    for (const auto& card : std::as_const(m_cards)) {
        const int index = m_input->findData(card.id);
        if (card.usbId == usbId && index >= 0) {
            m_input->setCurrentIndex(index);
            return true;
        }
    }
    return false;
}

void RecorderPanel::setBusy(bool busy)
{
    m_record->setEnabled(!busy && m_input->count() > 0);
    m_play->setEnabled(!busy && m_recorded);
    m_save->setEnabled(!busy && m_recorded);
    m_left->setEnabled(!busy);
    m_right->setEnabled(!busy);
    m_stop->setEnabled(busy);
}

void RecorderPanel::record()
{
    const auto id = m_input->currentData().toString();
    const auto card = std::ranges::find(m_cards, id, &AudioCard::id);
    if (card == m_cards.end()) {
        return;
    }
    m_cancel = createCancelFlag();
    m_status->setText(tr("Recording… Speak now."));
    auto request = recordCommand(*card, recordingFile(), m_seconds->value());
    request.cancelled = [flag = m_cancel] { return flag->load(); };
    setBusy(true);
    runAsync(
        this, [&runner = m_model.services().runner, request] { return runner.runChecked(request); },
        [this](const Result<ProcessOutput>& output) {
            m_recorded = output.has_value();
            setBusy(false);
            if (output) {
                showRecording();
            } else {
                m_status->setText(output.error().localized());
            }
        });
}

void RecorderPanel::showRecording()
{
    const auto waveform = parseWav(readBytes(recordingFile(), 256 << 20));
    if (!waveform) {
        m_status->setText(waveform.error().localized());
        return;
    }
    m_waveform->setWaveform(*waveform);
    const auto level = waveform->level();
    const auto figures = tr("%1 Hz, %2 channels, peak %3 dB, average %4 dB.")
                             .arg(waveform->sampleRate)
                             .arg(waveform->channels)
                             .arg(level.peak, 0, 'f', 1)
                             .arg(level.average, 0, 'f', 1);
    m_status->setText((level.isSilent() ? tr("The recording is silent: the microphone may be muted.")
                       : level.clipped  ? tr("The sound is distorted: reduce the level of the microphone.")
                                        : tr("The microphone works.")) +
                      " " + figures);
}

void RecorderPanel::play(const QString& file)
{
    const auto id = m_output->currentData().toString();
    const auto card = std::ranges::find(m_cards, id, &AudioCard::id);
    m_cancel = createCancelFlag();
    auto request = playCommand(file, card == m_cards.end() ? nullptr : &*card);
    request.cancelled = [flag = m_cancel] { return flag->load(); };
    setBusy(true);
    runAsync(
        this, [&runner = m_model.services().runner, request] { return runner.runChecked(request); },
        [this](const Result<ProcessOutput>& output) {
            setBusy(false);
            if (!output && output.error().code != ErrorCode::Cancelled) {
                m_status->setText(output.error().localized());
            }
        });
}

void RecorderPanel::playTone(int channel)
{
    const auto file = m_directory.filePath("tone.wav");
    if (const auto written = writePrivateFile(file, createTone(440, 1.5, channel)); !written) {
        m_status->setText(written.error().localized());
        return;
    }
    play(file);
}

} // namespace usk

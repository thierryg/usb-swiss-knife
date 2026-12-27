#include "gui/widgets/Charts.h"

#include "core/common/Units.h"
#include "gui/Theme.h"

#include <QPainter>

#include <algorithm>

namespace usk {

DriveMap::DriveMap(QWidget* parent) : QWidget(parent)
{
    setFixedHeight(64);
}

void DriveMap::setDrive(const Drive& drive)
{
    m_drive = drive;
    QStringList parts;
    for (const auto& volume : drive.disk.children) {
        parts << volume.path + " " + formatSize(volume.size);
    }
    setAccessibleName(tr("Map of the drive"));
    setAccessibleDescription(parts.join(", "));
    update();
}

void DriveMap::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto& colors = Theme::colors();
    const QRectF area = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    painter.setPen(colors.border);
    painter.setBrush(colors.raised);
    painter.drawRoundedRect(area, 6, 6);
    if (m_drive.disk.size == 0) {
        return;
    }
    auto volumes = m_drive.disk.children;
    if (volumes.isEmpty() && !m_drive.disk.filesystem.isEmpty()) {
        volumes << m_drive.disk;
    }
    const double scale = area.width() / static_cast<double>(m_drive.disk.size);
    for (const auto& volume : std::as_const(volumes)) {
        // A very small partition stays visible.
        const QRectF box(area.x() + static_cast<double>(volume.start) * scale + 2, area.y() + 2,
                         std::max(6.0, static_cast<double>(volume.size) * scale - 4), area.height() - 4);
        painter.setPen(QPen(volume.isEncrypted() ? colors.accent : colors.info, 1.5));
        painter.setBrush(colors.surface);
        painter.drawRoundedRect(box, 4, 4);
        if (volume.used > 0 && volume.size > 0) {
            QColor fill = colors.info;
            fill.setAlpha(50);
            painter.setPen(Qt::NoPen);
            painter.setBrush(fill);
            painter.drawRoundedRect(
                QRectF(box.x(), box.y(),
                       box.width() * std::min(1.0, static_cast<double>(volume.used) / static_cast<double>(volume.size)),
                       box.height()),
                4, 4);
        }
        painter.setPen(colors.text);
        const auto text = QString("%1\n%2").arg(volume.label.isEmpty() ? volume.path.section(u'/', -1) : volume.label,
                                                formatSize(volume.size));
        if (box.width() > 60) {
            painter.drawText(box.adjusted(8, 4, -6, -4), Qt::AlignLeft | Qt::AlignVCenter, text);
        }
    }
}

WaveformView::WaveformView(QWidget* parent) : QWidget(parent)
{
    setMinimumHeight(110);
    setAccessibleName(tr("Curve of the recording"));
}

void WaveformView::setWaveform(const Waveform& waveform)
{
    m_waveform = waveform;
    update();
}

void WaveformView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const auto& colors = Theme::colors();
    painter.fillRect(rect(), colors.raised);
    const double middle = height() / 2.0;
    painter.setPen(colors.border);
    painter.drawLine(QPointF(0, middle), QPointF(width(), middle));
    painter.setPen(colors.accent);
    const auto envelope = m_waveform.envelope(width());
    for (int x = 0; x < envelope.size(); ++x) {
        const double half = std::min(1.0, static_cast<double>(envelope[x])) * (middle - 4);
        painter.drawLine(QPointF(x, middle - half), QPointF(x, middle + half));
    }
}

EntropyView::EntropyView(QWidget* parent) : QWidget(parent)
{
    setMinimumHeight(120);
    setAccessibleName(tr("Nature of the data, from the start to the end"));
}

void EntropyView::setValues(const QList<float>& values)
{
    m_values = values;
    update();
}

void EntropyView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const auto& colors = Theme::colors();
    painter.fillRect(rect(), colors.raised);
    if (m_values.isEmpty()) {
        return;
    }
    const double step = static_cast<double>(width()) / static_cast<double>(m_values.size());
    for (int i = 0; i < m_values.size(); ++i) {
        const double value = std::clamp(static_cast<double>(m_values[i]) / 8, 0.0, 1.0);
        const double bar = std::max(1.0, value * height());
        painter.fillRect(QRectF(i * step, height() - bar, std::max(1.0, step - 1), bar),
                         value > 0.985 ? colors.warning : colors.info);
    }
}

} // namespace usk

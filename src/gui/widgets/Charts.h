/// @file Charts.h
/// Painted views: map of a drive, waveform, entropy.
#pragma once

#include "core/media/AudioTypes.h"
#include "core/storage/BlockTypes.h"

#include <QWidget>

namespace usk {

/// Partitions of a drive, side by side and in proportion to their size.
class DriveMap final : public QWidget
{
    Q_OBJECT

public:
    explicit DriveMap(QWidget* parent = nullptr);
    void setDrive(const Drive& drive);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Drive m_drive;
};

/// Curve of a recording.
class WaveformView final : public QWidget
{
    Q_OBJECT

public:
    explicit WaveformView(QWidget* parent = nullptr);
    void setWaveform(const Waveform& waveform);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Waveform m_waveform;
};

/// Entropy of the areas of an image: a low bar is empty, a full bar is random or encrypted.
class EntropyView final : public QWidget
{
    Q_OBJECT

public:
    explicit EntropyView(QWidget* parent = nullptr);
    void setValues(const QList<float>& values);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QList<float> m_values;
};

} // namespace usk

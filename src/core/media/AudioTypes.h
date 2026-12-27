/// @file AudioTypes.h
/// Sound cards and measurements of a recording.
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/common/Result.h"

#include <QList>
#include <QString>

namespace usk {

/// One format that a sound card supports.
struct AudioMode
{
    QString format; ///< "S16_LE", "S24_3LE"...
    int channels{0};
    QList<int> rates{};
    QString channelMap{};
};

/// A sound card, from /proc/asound.
struct AudioCard
{
    int index{0};
    QString id; ///< Short name for ALSA, such as "C920".
    QString name{};
    QString usbId{}; ///< Empty for a card that is not connected by USB.
    QList<AudioMode> playback{};
    QList<AudioMode> capture{};

    /// Name of the device for arecord and aplay. "plughw" converts the format when necessary.
    [[nodiscard]] QString device() const { return "plughw:CARD=" + id; }
};

/// Level of a recording.
struct AudioLevel
{
    double peak{0}; ///< In decibels relative to the full scale: 0 is the maximum.
    double average{0};
    bool clipped{false};
    [[nodiscard]] bool isSilent() const { return peak < -60; }
};

/// Samples of a WAV file, from -1 to 1. Several channels are mixed.
struct Waveform
{
    int sampleRate{0};
    int channels{0};
    QList<float> samples{};

    [[nodiscard]] double seconds() const
    {
        return sampleRate > 0 ? static_cast<double>(samples.size()) / sampleRate : 0;
    }
    [[nodiscard]] AudioLevel level() const;
    /// Highest amplitude of each of the `count` parts, to draw the waveform.
    [[nodiscard]] QList<float> envelope(int count) const;
};

/// Reads a 16-bit PCM file.
[[nodiscard]] Result<Waveform> parseWav(const QByteArray& data);
/// Creates a pure tone in the left channel (0), the right channel (1) or both (-1).
[[nodiscard]] QByteArray createTone(double frequency, double seconds, int channel);

/// Parses the text of /proc/asound/cardN/streamN.
void parseStream(const QString& text, AudioCard& card);

/// Lists the sound cards.
class AudioInventory
{
public:
    explicit AudioInventory(QString procRoot = "/proc", QString sysfsRoot = "/sys")
        : m_proc(std::move(procRoot)), m_sysfs(std::move(sysfsRoot))
    {
    }
    [[nodiscard]] QList<AudioCard> cards() const;

private:
    QString m_proc;
    QString m_sysfs;
};

/// Command that records a card in a file. arecord also repairs the header when it is stopped.
[[nodiscard]] ProcessRequest recordCommand(const AudioCard& card, const QString& file, int seconds);
/// Command that plays a file. An empty card is the default output of the session.
[[nodiscard]] ProcessRequest playCommand(const QString& file, const AudioCard* card);

} // namespace usk

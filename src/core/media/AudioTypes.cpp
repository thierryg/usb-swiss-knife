#include "core/media/AudioTypes.h"

#include "core/common/FileSystem.h"
#include "core/media/V4l2Camera.h"

#include <QDir>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace usk {
namespace {

constexpr double SILENCE = -100;

double toDecibels(double amplitude)
{
    return amplitude > 0 ? std::max(SILENCE, 20 * std::log10(amplitude)) : SILENCE;
}

/// Prefers 48 kHz, which every sound server uses, then the highest rate.
int preferredRate(const QList<AudioMode>& modes)
{
    int best = 0;
    for (const auto& mode : modes) {
        if (mode.rates.contains(48000)) {
            return 48000;
        }
        for (const int rate : mode.rates) {
            best = std::max(best, rate);
        }
    }
    return best > 0 ? best : 48000;
}

} // namespace

AudioLevel Waveform::level() const
{
    double peak = 0;
    double sum = 0;
    int full = 0;
    for (const float sample : samples) {
        const double value = std::abs(static_cast<double>(sample));
        peak = std::max(peak, value);
        sum += value * value;
        full += value >= 0.999 ? 1 : 0;
    }
    AudioLevel level;
    level.peak = toDecibels(peak);
    level.average = toDecibels(samples.isEmpty() ? 0 : std::sqrt(sum / static_cast<double>(samples.size())));
    level.clipped = full > 3;
    return level;
}

QList<float> Waveform::envelope(int count) const
{
    QList<float> result(std::max(0, count), 0.0F);
    if (samples.isEmpty()) {
        return result;
    }
    for (qsizetype i = 0; i < samples.size(); ++i) {
        auto& bucket = result[i * count / samples.size()];
        bucket = std::max(bucket, std::abs(samples[i]));
    }
    return result;
}

Result<Waveform> parseWav(const QByteArray& data)
{
    const auto invalid = [] { return fail(ErrorCode::Format, USK_TEXT("The recording is not a valid WAV file.")); };
    if (data.size() < 12 || !data.startsWith("RIFF") || data.mid(8, 4) != "WAVE") {
        return invalid();
    }
    const auto* bytes = reinterpret_cast<const uchar*>(data.constData());
    Waveform wave;
    int bits = 0;
    for (qsizetype offset = 12; offset + 8 <= data.size();) {
        const auto id = data.mid(offset, 4);
        // An interrupted recording announces more data than it contains.
        const auto size = std::min<qsizetype>(qFromLittleEndian<quint32>(bytes + offset + 4), data.size() - offset - 8);
        const auto* content = bytes + offset + 8;
        if (id == "fmt " && size >= 16) {
            wave.channels = qFromLittleEndian<quint16>(content + 2);
            wave.sampleRate = static_cast<int>(qFromLittleEndian<quint32>(content + 4));
            bits = qFromLittleEndian<quint16>(content + 14);
        } else if (id == "data") {
            if (bits != 16 || wave.channels < 1 || wave.channels > 32 || wave.sampleRate <= 0) {
                return invalid();
            }
            const auto frames = size / (2 * wave.channels);
            wave.samples.reserve(frames);
            for (qsizetype frame = 0; frame < frames; ++frame) {
                float sum = 0;
                for (int channel = 0; channel < wave.channels; ++channel) {
                    sum +=
                        static_cast<float>(qFromLittleEndian<qint16>(content + 2 * (frame * wave.channels + channel))) /
                        32768.0F;
                }
                wave.samples << sum / static_cast<float>(wave.channels);
            }
            return wave;
        }
        offset += 8 + size + (size & 1);
    }
    return invalid();
}

QByteArray createTone(double frequency, double seconds, int channel)
{
    constexpr int RATE = 48000;
    const auto frames = static_cast<quint32>(seconds * RATE);
    const quint32 size = frames * 4;
    QByteArray data;
    const auto add16 = [&data](quint16 value) {
        const auto little = qToLittleEndian(value);
        data.append(reinterpret_cast<const char*>(&little), 2);
    };
    const auto add32 = [&data](quint32 value) {
        const auto little = qToLittleEndian(value);
        data.append(reinterpret_cast<const char*>(&little), 4);
    };
    data += "RIFF";
    add32(36 + size);
    data += "WAVEfmt ";
    add32(16);
    add16(1);
    add16(2);
    add32(RATE);
    add32(RATE * 4);
    add16(4);
    add16(16);
    data += "data";
    add32(size);
    const double fade = std::min(0.05 * RATE, frames / 4.0); // Avoids a click.
    for (quint32 i = 0; i < frames; ++i) {
        const double envelope = std::min({1.0, i / fade, (frames - i) / fade});
        const double value = 0.3 * envelope * std::sin(2 * std::numbers::pi * frequency * i / RATE);
        const auto sample = static_cast<quint16>(static_cast<qint16>(value * 32767));
        add16(channel == 1 ? 0 : sample);
        add16(channel == 0 ? 0 : sample);
    }
    return data;
}

void parseStream(const QString& text, AudioCard& card)
{
    QList<AudioMode>* direction = nullptr;
    AudioMode mode;
    const auto store = [&] {
        if (direction != nullptr && !mode.format.isEmpty()) {
            *direction << mode;
        }
        mode = {};
    };
    for (const auto& raw : text.split(u'\n')) {
        const auto line = raw.trimmed();
        const auto value = line.section(u':', 1).trimmed();
        if (line == "Playback:" || line == "Capture:") {
            store();
            direction = line == "Playback:" ? &card.playback : &card.capture;
        } else if (line.startsWith("Altset")) {
            store();
        } else if (line.startsWith("Format:")) {
            mode.format = value;
        } else if (line.startsWith("Channels:")) {
            mode.channels = value.toInt();
        } else if (line.startsWith("Rates:")) {
            for (const auto& rate : value.split(u',')) {
                if (const int number = rate.trimmed().toInt(); number > 0) {
                    mode.rates << number;
                }
            }
        } else if (line.startsWith("Channel map:")) {
            mode.channelMap = value;
        }
    }
    store();
}

QList<AudioCard> AudioInventory::cards() const
{
    QList<AudioCard> cards;
    const QDir directory(m_proc + "/asound");
    for (const auto& name : directory.entryList({"card*"}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool valid = false;
        AudioCard card;
        card.index = name.mid(4).toInt(&valid);
        if (!valid) {
            continue;
        }
        const auto path = directory.filePath(name);
        card.id = readText(path + "/id");
        for (const auto& stream : QDir(path).entryList({"stream*"}, QDir::Files)) {
            const auto text = readText(path + '/' + stream);
            // "GN Netcom A/S Jabra at usb-0000:00:14.0-2.1.3, full speed : USB Audio"
            card.name = text.section(u'\n', 0, 0).section(" at usb-", 0, 0).trimmed();
            parseStream(text, card);
        }
        if (card.name.isEmpty()) {
            card.name = card.id;
        }
        card.usbId = usbAncestor(m_sysfs + "/class/sound/" + name + "/device");
        cards << card;
    }
    std::ranges::sort(cards, {}, &AudioCard::index);
    return cards;
}

ProcessRequest recordCommand(const AudioCard& card, const QString& file, int seconds)
{
    int channels = 1;
    for (const auto& mode : card.capture) {
        channels = std::max(channels, std::min(mode.channels, 2));
    }
    return {"arecord",
            {"--quiet", "--device", card.device(), "--file-type", "wav", "--format", "S16_LE", "--rate",
             QString::number(preferredRate(card.capture)), "--channels", QString::number(channels), "--duration",
             QString::number(seconds), file},
            {},
            std::chrono::seconds(seconds + 10)};
}

ProcessRequest playCommand(const QString& file, const AudioCard* card)
{
    QStringList arguments{"--quiet"};
    if (card != nullptr) {
        arguments << "--device" << card->device();
    }
    return {"aplay", arguments << file, {}, std::chrono::minutes(2)};
}

} // namespace usk

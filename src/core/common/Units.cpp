#include "core/common/Units.h"

#include <QLocale>
#include <QRegularExpression>

#include <array>
#include <cmath>

namespace usk {

QString formatSize(quint64 bytes)
{
    return QLocale().formattedDataSize(static_cast<qint64>(bytes), bytes < 1000 ? 0 : 1, QLocale::DataSizeSIFormat);
}

std::optional<quint64> parseSize(const QString& text)
{
    static const QRegularExpression pattern(R"(^\s*(\d+(?:[.,]\d+)?)\s*(?:([KMGT])(i[BO]|[BO])?|[BO])?\s*$)",
                                            QRegularExpression::CaseInsensitiveOption);
    const auto match = pattern.match(text);
    if (!match.hasMatch()) {
        return std::nullopt;
    }
    // "4 GB" and "4 Go" are decimal, "4G" and "4 GiB" are binary.
    const double base = match.captured(3).size() == 1 ? 1000 : 1024;
    const auto unit = match.captured(2).toUpper();
    const int power = unit.isEmpty() ? 0 : static_cast<int>(QString("KMGT").indexOf(unit)) + 1;
    const double value = match.captured(1).replace(',', '.').toDouble() * std::pow(base, power);
    if (value >= 9.0e18) {
        return std::nullopt;
    }
    return static_cast<quint64>(value);
}

QString formatDuration(qint64 seconds)
{
    if (seconds >= 3600) {
        return QString("%1 h %2 min").arg(seconds / 3600).arg(seconds % 3600 / 60, 2, 10, QChar('0'));
    }
    if (seconds >= 60) {
        return QString("%1 min %2 s").arg(seconds / 60).arg(seconds % 60, 2, 10, QChar('0'));
    }
    return QString("%1 s").arg(seconds);
}

} // namespace usk

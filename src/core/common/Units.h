/// @file Units.h
/// Conversion of sizes between bytes and text.
#pragma once

#include <QString>

#include <optional>

namespace usk {

inline constexpr quint64 KiB = 1024;
inline constexpr quint64 MiB = 1024 * KiB;
inline constexpr quint64 GiB = 1024 * MiB;

/// Decimal units (GB), as printed on the packaging of a drive.
[[nodiscard]] QString formatSize(quint64 bytes);

/// Reads "512M", "4 GiB", "1.5G" or a number of bytes. K, M, G and T are binary units, KB, MB, GB
/// and TB are decimal.
[[nodiscard]] std::optional<quint64> parseSize(const QString& text);

/// Text such as "2 h 05 min", "3 min 20 s" or "12 s".
[[nodiscard]] QString formatDuration(qint64 seconds);

} // namespace usk

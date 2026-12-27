/// @file HidReport.h
/// Decoding of the report descriptors of the input devices.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

namespace usk {

/// A function announced by an input device.
struct HidCollection
{
    quint16 usagePage{0};
    quint16 usage{0};

    [[nodiscard]] QString name() const;
    [[nodiscard]] bool isKeyboard() const { return usagePage == 0x01 && (usage == 0x06 || usage == 0x07); }
};

/// Lists the application collections of a report descriptor. Truncated or malformed data gives
/// the collections read so far.
[[nodiscard]] QList<HidCollection> parseHidDescriptor(const QByteArray& data);

} // namespace usk

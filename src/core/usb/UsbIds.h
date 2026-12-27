/// @file UsbIds.h
/// Names of the vendors and the products, from the public database usb.ids.
#pragma once

#include <QHash>
#include <QString>

namespace usk {

/// Read-only lookup table. The file is parsed once, when the object is created.
class UsbIds
{
public:
    /// Loads the first database of the usual locations of the distributions.
    [[nodiscard]] static UsbIds loadSystem();
    [[nodiscard]] static UsbIds loadFile(const QString& path);

    [[nodiscard]] QString vendor(quint16 vendorId) const { return m_vendors.value(vendorId); }
    [[nodiscard]] QString product(quint16 vendorId, quint16 productId) const
    {
        return m_products.value(static_cast<quint32>(vendorId) << 16 | productId);
    }
    [[nodiscard]] bool isEmpty() const { return m_vendors.isEmpty(); }

private:
    QHash<quint16, QString> m_vendors;
    QHash<quint32, QString> m_products;
};

} // namespace usk

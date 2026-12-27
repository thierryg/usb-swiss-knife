/// @file SerialPort.h
/// Terminal for the USB serial adapters.
#pragma once

#include "core/common/FileSystem.h"
#include "core/common/Result.h"

#include <QObject>
#include <QSocketNotifier>

#include <memory>

namespace usk {

struct SerialSettings
{
    int baudRate{115200};
    int dataBits{8};
    enum class Parity { None, Even, Odd } parity{Parity::None};
    int stopBits{1};
    bool hardwareFlowControl{false};
};

/// Serial line in raw mode.
class SerialPort final : public QObject
{
    Q_OBJECT

public:
    explicit SerialPort(QObject* parent = nullptr) : QObject(parent) {}
    ~SerialPort() override { close(); }

    [[nodiscard]] Status open(const QString& node, const usk::SerialSettings& settings);
    void close();
    [[nodiscard]] bool isOpen() const { return m_file.isValid(); }
    [[nodiscard]] Status write(const QByteArray& data);

    [[nodiscard]] static const QList<int>& baudRates();

signals:
    void received(const QByteArray& data);
    /// The adapter was removed.
    void closed();

private:
    void receive();

    FileDescriptor m_file;
    std::unique_ptr<QSocketNotifier> m_notifier;
};

} // namespace usk

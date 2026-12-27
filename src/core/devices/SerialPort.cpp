#include "core/devices/SerialPort.h"

#include <QFile>

#include <array>
#include <cerrno>

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace usk {
namespace {

struct Baud
{
    int rate;
    speed_t constant;
};
constexpr std::array BAUDS{Baud{1200, B1200},     Baud{2400, B2400},     Baud{4800, B4800},
                           Baud{9600, B9600},     Baud{19200, B19200},   Baud{38400, B38400},
                           Baud{57600, B57600},   Baud{115200, B115200}, Baud{230400, B230400},
                           Baud{460800, B460800}, Baud{921600, B921600}, Baud{1500000, B1500000}};

} // namespace

const QList<int>& SerialPort::baudRates()
{
    static const QList<int> rates = [] {
        QList<int> list;
        for (const auto& baud : BAUDS) {
            list << baud.rate;
        }
        return list;
    }();
    return rates;
}

Status SerialPort::open(const QString& node, const SerialSettings& settings)
{
    close();
    speed_t speed = 0;
    for (const auto& baud : BAUDS) {
        speed = baud.rate == settings.baudRate ? baud.constant : speed;
    }
    if (speed == 0 || settings.dataBits < 5 || settings.dataBits > 8) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("Invalid settings for the serial port."));
    }
    FileDescriptor file(::open(QFile::encodeName(node).constData(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC));
    if (!file.isValid()) {
        return failErrno(errno == EACCES ? Message(USK_TEXT("Access to %1 is refused. Your account must belong to "
                                                            "the group dialout, or uucp."),
                                                   {node})
                                         : Message(USK_TEXT("Cannot open the serial port %1."), {node}));
    }
    termios line{};
    if (::tcgetattr(file.get(), &line) != 0) {
        return failErrno({USK_TEXT("Cannot open the serial port %1."), {node}});
    }
    ::cfmakeraw(&line);
    ::cfsetspeed(&line, speed);
    static constexpr std::array<tcflag_t, 4> sizes{CS5, CS6, CS7, CS8};
    line.c_cflag &= ~static_cast<tcflag_t>(CSIZE | PARENB | PARODD | CSTOPB | CRTSCTS);
    line.c_cflag |= sizes[static_cast<size_t>(settings.dataBits - 5)] | CLOCAL | CREAD;
    line.c_cflag |= settings.stopBits == 2 ? CSTOPB : 0U;
    line.c_cflag |= settings.hardwareFlowControl ? CRTSCTS : 0U;
    if (settings.parity != SerialSettings::Parity::None) {
        line.c_cflag |= PARENB | (settings.parity == SerialSettings::Parity::Odd ? PARODD : 0U);
    }
    if (::tcsetattr(file.get(), TCSANOW, &line) != 0) {
        return failErrno(USK_TEXT("Invalid settings for the serial port."));
    }
    ::ioctl(file.get(), TIOCEXCL);
    m_file = std::move(file);
    m_notifier = std::make_unique<QSocketNotifier>(m_file.get(), QSocketNotifier::Read);
    connect(m_notifier.get(), &QSocketNotifier::activated, this, &SerialPort::receive);
    return {};
}

void SerialPort::close()
{
    if (m_notifier) {
        m_notifier->setEnabled(false);
        m_notifier.release()->deleteLater(); // It can be the origin of the current call.
    }
    m_file.reset();
}

Status SerialPort::write(const QByteArray& data)
{
    for (qsizetype done = 0; done < data.size();) {
        const auto count = ::write(m_file.get(), data.constData() + done, static_cast<size_t>(data.size() - done));
        if (count > 0) {
            done += count;
            continue;
        }
        pollfd waiting{m_file.get(), POLLOUT, 0};
        if ((errno != EAGAIN && errno != EINTR) || ::poll(&waiting, 1, 1000) <= 0) {
            return failErrno(USK_TEXT("The serial port does not accept the data."));
        }
    }
    return {};
}

void SerialPort::receive()
{
    std::array<char, 4096> buffer{};
    const auto count = ::read(m_file.get(), buffer.data(), buffer.size());
    if (count > 0) {
        emit received(QByteArray(buffer.data(), static_cast<int>(count)));
    } else if (count == 0 || (errno != EAGAIN && errno != EINTR)) {
        close();
        emit closed();
    }
}

} // namespace usk

#include "core/storage/SystemPort.h"

#include <QDir>
#include <QFile>
#include <QThread>

#include <array>
#include <cerrno>
#include <cstring>
#include <memory>
#include <vector>

#include <fcntl.h>
#include <grp.h>
#include <linux/loop.h>
#include <pwd.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace usk {
namespace {

/// Sends a file descriptor, or the value of errno, through a socket. Only uses functions that
/// are allowed between fork() and exit() in a program with several threads.
void sendDescriptor(int socket, int descriptor, int error)
{
    iovec data{&error, sizeof(error)};
    alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(int))> control{};
    msghdr message{};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    if (descriptor >= 0) {
        message.msg_control = control.data();
        message.msg_controllen = control.size();
        auto* header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(int));
        std::memcpy(CMSG_DATA(header), &descriptor, sizeof(int));
    }
    [[maybe_unused]] const auto sent = ::sendmsg(socket, &message, 0);
}

FileDescriptor receiveDescriptor(int socket, int& error)
{
    iovec data{&error, sizeof(error)};
    alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(int))> control{};
    msghdr message{};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    message.msg_control = control.data();
    message.msg_controllen = control.size();
    if (::recvmsg(socket, &message, MSG_CMSG_CLOEXEC) <= 0) {
        error = EIO;
        return {};
    }
    const auto* header = CMSG_FIRSTHDR(&message);
    if (header == nullptr || header->cmsg_type != SCM_RIGHTS) {
        return {};
    }
    int descriptor = -1;
    std::memcpy(&descriptor, CMSG_DATA(header), sizeof(int));
    return FileDescriptor(descriptor);
}

} // namespace

LinuxSystemPort::LinuxSystemPort(uid_t user, QString runtimeDirectory)
    : m_user(user), m_runtime(std::move(runtimeDirectory))
{
    if (const auto* entry = ::getpwuid(user)) {
        m_group = entry->pw_gid;
        m_userName = entry->pw_name;
    }
}

bool LinuxSystemPort::nodeExists(const QString& path) const
{
    struct stat info
    {
    };
    return ::stat(QFile::encodeName(path).constData(), &info) == 0 && S_ISBLK(info.st_mode);
}

Result<Guard> LinuxSystemPort::lockDrive(const QString& node)
{
    auto file = std::make_shared<FileDescriptor>(::open(QFile::encodeName(node).constData(), O_RDONLY | O_CLOEXEC));
    if (!file->isValid()) {
        return failErrno({USK_TEXT("Cannot open the drive %1."), {node}});
    }
    // systemd-udevd respects this lock, see https://systemd.io/BLOCK_DEVICE_LOCKING. It can hold
    // the lock itself for a moment, right after the connection.
    for (int attempt = 0; ::flock(file->get(), LOCK_EX | LOCK_NB) != 0; ++attempt) {
        if (attempt == 50) {
            return fail(ErrorCode::Conflict, {USK_TEXT("Another program is working on the drive %1."), {node}});
        }
        QThread::msleep(100);
    }
    return Guard([file] { file->reset(); });
}

Status LinuxSystemPort::unmount(const QString& mountPoint)
{
    const auto path = QFile::encodeName(mountPoint);
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (::umount2(path.constData(), UMOUNT_NOFOLLOW) == 0 || errno == EINVAL || errno == ENOENT) {
            return {};
        }
        if (errno != EBUSY) {
            break;
        }
        QThread::msleep(100);
    }
    return failErrno({USK_TEXT("Cannot unmount %1. Close the files that are open on the drive."), {mountPoint}});
}

Result<QString> LinuxSystemPort::createDirectory() const
{
    const auto base = QFile::encodeName(m_runtime);
    if (::mkdir(base.constData(), 0700) != 0 && errno != EEXIST) {
        return failErrno({USK_TEXT("Cannot create the directory %1."), {m_runtime}});
    }
    struct stat info
    {
    };
    if (::lstat(base.constData(), &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != ::geteuid() ||
        (info.st_mode & 0077) != 0) {
        return fail(ErrorCode::Unsafe, {USK_TEXT("The directory %1 is not private."), {m_runtime}});
    }
    QByteArray name = base + "/XXXXXX";
    if (::mkdtemp(name.data()) == nullptr) {
        return failErrno({USK_TEXT("Cannot create the directory %1."), {m_runtime}});
    }
    return QFile::decodeName(name);
}

Result<Mount> LinuxSystemPort::mountAt(const QString& source, const QStringList& types, unsigned long flags) const
{
    const auto directory = createDirectory();
    if (!directory) {
        return std::unexpected(directory.error());
    }
    const auto target = QFile::encodeName(*directory);
    for (const auto& type : types) {
        const char* options = type == "vfat" ? "utf8,shortname=mixed" : "";
        if (::mount(QFile::encodeName(source).constData(), target.constData(), type.toLatin1().constData(),
                    flags | MS_NOSUID | MS_NODEV | MS_NOEXEC, options) == 0) {
            return Mount{*directory, Guard([target] {
                             for (int i = 0; ::umount2(target.constData(), 0) != 0 && i < 50; ++i) {
                                 QThread::msleep(100);
                             }
                             ::rmdir(target.constData());
                         })};
        }
    }
    auto error = failErrno({USK_TEXT("Cannot mount %1."), {source}});
    ::rmdir(target.constData());
    return error;
}

Result<Mount> LinuxSystemPort::mountVolume(const QString& node, const QString& filesystem)
{
    return mountAt(node, {filesystem}, 0);
}

Result<Mount> LinuxSystemPort::mountImage(const FileDescriptor& image)
{
    const FileDescriptor control(::open("/dev/loop-control", O_RDWR | O_CLOEXEC));
    for (int attempt = 0; attempt < 10; ++attempt) {
        const int number = control.isValid() ? ::ioctl(control.get(), LOOP_CTL_GET_FREE) : -1;
        if (number < 0) {
            break;
        }
        const auto node = QString("/dev/loop%1").arg(number);
        FileDescriptor loop(::open(node.toLatin1().constData(), O_RDONLY | O_CLOEXEC));
        // The descriptor is used directly. The file can be on a file system that root cannot
        // access by its path, such as FUSE. Another program can take the device meanwhile.
        if (!loop.isValid() || ::ioctl(loop.get(), LOOP_SET_FD, image.get()) != 0) {
            continue;
        }
        loop_info64 info{};
        info.lo_flags = LO_FLAGS_READ_ONLY | LO_FLAGS_AUTOCLEAR;
        if (::ioctl(loop.get(), LOOP_SET_STATUS64, &info) != 0) {
            ::ioctl(loop.get(), LOOP_CLR_FD, 0);
            break;
        }
        // UDF first: an image of Windows also has an ISO 9660 part, with a single text file.
        auto mounted = mountAt(node, {"udf", "iso9660"}, MS_RDONLY);
        if (!mounted) {
            ::ioctl(loop.get(), LOOP_CLR_FD, 0);
        }
        return mounted; // The loop device disappears when the volume is unmounted.
    }
    return failErrno(USK_TEXT("No loop device is available to read the image."));
}

Result<FileDescriptor> LinuxSystemPort::openAsUser(const QString& path, Access access)
{
    const auto name = QFile::encodeName(path);
    const int flags = O_CLOEXEC | (access == Access::Read ? O_RDONLY | O_NONBLOCK : O_WRONLY | O_CREAT | O_EXCL);
    const Message problem{
        access == Access::Read ? USK_TEXT("Cannot open the file %1.") : USK_TEXT("Cannot create the file %1."), {path}};
    if (m_user == ::geteuid()) {
        FileDescriptor file(::open(name.constData(), flags, 0600));
        return file.isValid() ? Result<FileDescriptor>(std::move(file)) : failErrno(problem);
    }

    // A child process takes the complete identity of the user and sends the open file back. This
    // also works on the file systems that refuse root, such as sshfs and NFS.
    std::array<int, 2> sockets{};
    if (::socketpair(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0, sockets.data()) != 0) {
        return failErrno(problem);
    }
    const FileDescriptor parentEnd(sockets[0]);
    FileDescriptor childEnd(sockets[1]);
    std::vector<gid_t> groups(256);
    int count = static_cast<int>(groups.size());
    if (m_userName.isEmpty() || ::getgrouplist(m_userName.constData(), m_group, groups.data(), &count) < 0) {
        groups.assign(1, m_group);
        count = 1;
    }
    const pid_t child = ::fork();
    if (child == 0) {
        int descriptor = -1;
        if (::setgroups(static_cast<size_t>(count), groups.data()) == 0 &&
            ::setresgid(m_group, m_group, m_group) == 0 && ::setresuid(m_user, m_user, m_user) == 0) {
            descriptor = ::open(name.constData(), flags, 0600);
        }
        sendDescriptor(childEnd.get(), descriptor, descriptor < 0 ? errno : 0);
        ::_exit(0);
    }
    childEnd.reset();
    if (child < 0) {
        return failErrno(problem);
    }
    int error = 0;
    auto file = receiveDescriptor(parentEnd.get(), error);
    while (::waitpid(child, nullptr, 0) < 0 && errno == EINTR) {
    }
    if (!file.isValid()) {
        errno = error;
        return failErrno(problem);
    }
    return file;
}

Result<Mount> LinuxSystemPort::createKeyFile(const Secret& secret)
{
    const auto directory = createDirectory(); // /run is a tmpfs: nothing reaches a disk.
    if (!directory) {
        return std::unexpected(directory.error());
    }
    const auto path = *directory + "/key";
    const auto name = QFile::encodeName(path);
    const auto parent = QFile::encodeName(*directory);
    Guard guard([name, parent, size = secret.size()] {
        if (const FileDescriptor file(::open(name.constData(), O_WRONLY | O_CLOEXEC)); file.isValid()) {
            const QByteArray zeros(size, '\0');
            [[maybe_unused]] const auto written = ::write(file.get(), zeros.constData(), static_cast<size_t>(size));
        }
        ::unlink(name.constData());
        ::rmdir(parent.constData());
    });
    const FileDescriptor file(::open(name.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
    if (!file.isValid() ||
        ::write(file.get(), secret.reveal().constData(), static_cast<size_t>(secret.size())) != secret.size()) {
        return failErrno(USK_TEXT("The key cannot be stored in memory."));
    }
    return Mount{path, std::move(guard)};
}

} // namespace usk

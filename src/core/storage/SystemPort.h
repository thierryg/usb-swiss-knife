/// @file SystemPort.h
/// Operations of the kernel that need the rights of root.
#pragma once

#include "core/common/FileSystem.h"
#include "core/common/Result.h"
#include "core/common/Secret.h"

#include <QString>

#include <functional>

#include <sys/types.h>

namespace usk {

/// Undoes an action when it goes out of scope.
class Guard
{
public:
    Guard() = default;
    explicit Guard(std::function<void()> undo) : m_undo(std::move(undo)) {}
    Guard(Guard&& other) noexcept : m_undo(std::exchange(other.m_undo, nullptr)) {}
    Guard& operator=(Guard&& other) noexcept
    {
        std::swap(m_undo, other.m_undo);
        return *this;
    }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
    ~Guard() { release(); }

    /// Undoes the action now.
    void release()
    {
        if (auto undo = std::exchange(m_undo, nullptr)) {
            undo();
        }
    }

private:
    std::function<void()> m_undo;
};

/// A mounted volume. It is unmounted with the guard.
struct Mount
{
    QString path;
    Guard guard{};
};

/// Port to the kernel. The tests replace it with a simulation.
class ISystemPort
{
public:
    enum class Access { Read, Create };

    virtual ~ISystemPort() = default;

    /// Prevents udev and the desktop from probing or mounting the drive during the operation.
    [[nodiscard]] virtual Result<Guard> lockDrive(const QString& node) = 0;
    [[nodiscard]] virtual Status unmount(const QString& mountPoint) = 0;
    /// Mounts a volume in a private directory, without support for devices or set-UID programs.
    [[nodiscard]] virtual Result<Mount> mountVolume(const QString& node, const QString& filesystem) = 0;
    /// Mounts the content of an ISO, read-only.
    [[nodiscard]] virtual Result<Mount> mountImage(const FileDescriptor& image) = 0;
    /// Opens a file with the rights of the user who started the operation, never with those of
    /// root. The user can therefore not read or write a file through the helper.
    [[nodiscard]] virtual Result<FileDescriptor> openAsUser(const QString& path, Access access) = 0;
    /// Stores a key in memory, in a file that only root can read.
    [[nodiscard]] virtual Result<Mount> createKeyFile(const Secret& secret) = 0;
    /// Identity of the user who started the operation.
    [[nodiscard]] virtual uid_t userId() const = 0;
    [[nodiscard]] virtual gid_t groupId() const = 0;
    [[nodiscard]] virtual bool nodeExists(const QString& path) const = 0;
};

/// Implementation for Linux.
class LinuxSystemPort final : public ISystemPort
{
public:
    /// @param user the user who started the helper, given by pkexec or sudo.
    explicit LinuxSystemPort(uid_t user, QString runtimeDirectory = "/run/usb-swiss-knife");

    [[nodiscard]] Result<Guard> lockDrive(const QString& node) override;
    [[nodiscard]] Status unmount(const QString& mountPoint) override;
    [[nodiscard]] Result<Mount> mountVolume(const QString& node, const QString& filesystem) override;
    [[nodiscard]] Result<Mount> mountImage(const FileDescriptor& image) override;
    [[nodiscard]] Result<FileDescriptor> openAsUser(const QString& path, Access access) override;
    [[nodiscard]] Result<Mount> createKeyFile(const Secret& secret) override;
    [[nodiscard]] uid_t userId() const override { return m_user; }
    [[nodiscard]] gid_t groupId() const override { return m_group; }
    [[nodiscard]] bool nodeExists(const QString& path) const override;

private:
    [[nodiscard]] Result<QString> createDirectory() const;
    [[nodiscard]] Result<Mount> mountAt(const QString& source, const QStringList& types, unsigned long flags) const;

    uid_t m_user;
    gid_t m_group{0};
    QByteArray m_userName;
    QString m_runtime;
};

} // namespace usk

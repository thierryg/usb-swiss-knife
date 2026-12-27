#include "core/storage/VolumeManager.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusObjectPath>
#include <QDBusReply>

#include <functional>

namespace usk {
namespace {

constexpr auto SERVICE = "org.freedesktop.UDisks2";

/// "/dev/mapper/luks-1" is published as ".../block_devices/dm_2d0", so the service is asked.
Result<QString> objectPath(const QString& node)
{
    QDBusInterface manager(SERVICE, "/org/freedesktop/UDisks2/Manager", "org.freedesktop.UDisks2.Manager",
                           QDBusConnection::systemBus());
    const QDBusReply<QList<QDBusObjectPath>> reply =
        manager.call("ResolveDevice", QVariantMap{{"path", node}}, QVariantMap{});
    if (!reply.isValid()) {
        return fail(ErrorCode::Process, USK_TEXT("The UDisks2 service does not answer."), reply.error().message());
    }
    if (reply.value().isEmpty()) {
        return fail(ErrorCode::NotFound, {USK_TEXT("The drive %1 is not connected any more."), {node}});
    }
    return reply.value().first().path();
}

/// Calls a method and allows the service to ask for a password.
Result<QDBusMessage> call(const QString& path, const char* interface, const char* method, const QVariantList& arguments)
{
    auto message =
        QDBusMessage::createMethodCall(SERVICE, path, QString("org.freedesktop.UDisks2.") + interface, method);
    message.setArguments(arguments);
    message.setInteractiveAuthorizationAllowed(true);
    auto reply = QDBusConnection::systemBus().call(message, QDBus::Block, 120'000);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        return fail(ErrorCode::Process, USK_TEXT("The UDisks2 service refused the operation."), reply.errorMessage());
    }
    return reply;
}

Result<QDBusMessage> callNode(const QString& node, const char* interface, const char* method,
                              const QVariantList& arguments)
{
    const auto path = objectPath(node);
    return path ? call(*path, interface, method, arguments) : std::unexpected(path.error());
}

} // namespace

Result<QString> VolumeManager::mount(const QString& node)
{
    const auto reply = callNode(node, "Filesystem", "Mount", {QVariantMap{}});
    return reply ? Result<QString>(reply->arguments().value(0).toString()) : std::unexpected(reply.error());
}

Status VolumeManager::unmount(const QString& node)
{
    USK_TRY(callNode(node, "Filesystem", "Unmount", {QVariantMap{}}));
    return {};
}

Result<QString> VolumeManager::unlock(const QString& node, const Secret& passphrase)
{
    const auto reply = callNode(node, "Encrypted", "Unlock", {QString::fromUtf8(passphrase.reveal()), QVariantMap{}});
    if (!reply) {
        return std::unexpected(reply.error());
    }
    const auto path = reply->arguments().value(0).value<QDBusObjectPath>().path();
    QDBusInterface block(SERVICE, path, "org.freedesktop.UDisks2.Block", QDBusConnection::systemBus());
    // The property is an array of bytes that ends with a zero.
    return QString::fromUtf8(block.property("PreferredDevice").toByteArray().constData());
}

Status VolumeManager::lock(const QString& node)
{
    USK_TRY(callNode(node, "Encrypted", "Lock", {QVariantMap{}}));
    return {};
}

Status VolumeManager::eject(const Drive& drive)
{
    const std::function<Status(const Volume&)> release = [&](const Volume& volume) -> Status {
        bool opened = false;
        for (const auto& child : volume.children) {
            USK_TRY(release(child));
            opened = opened || child.type == "crypt";
        }
        if (volume.isMounted()) {
            USK_TRY(unmount(volume.path));
        }
        return opened ? lock(volume.path) : Status{};
    };
    USK_TRY(release(drive.disk));
    const auto path = objectPath(drive.disk.path);
    if (!path) {
        return std::unexpected(path.error());
    }
    QDBusInterface block(SERVICE, *path, "org.freedesktop.UDisks2.Block", QDBusConnection::systemBus());
    const auto object = block.property("Drive").value<QDBusObjectPath>().path();
    USK_TRY(call(object, "Drive", "PowerOff", {QVariantMap{}}));
    return {};
}

} // namespace usk

#include "core/common/FileSystem.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <unistd.h>

namespace usk {

QByteArray readBytes(const QString& path, qint64 limit)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.read(limit) : QByteArray();
}

QString readText(const QString& path)
{
    return QString::fromUtf8(readBytes(path)).trimmed();
}

qulonglong readNumber(const QString& path, int base, qulonglong fallback)
{
    bool valid = false;
    const auto value = readText(path).toULongLong(&valid, base);
    return valid ? value : fallback;
}

QString linkName(const QString& path)
{
    const QFileInfo info(path);
    return info.isSymLink() ? QFileInfo(info.symLinkTarget()).fileName() : QString();
}

Status writePrivateFile(const QString& path, const QByteArray& content)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) ||
        file.write(content) != content.size() || !file.commit()) {
        return fail(ErrorCode::Io, {USK_TEXT("Cannot write the file %1."), {path}}, file.errorString());
    }
    return {};
}

void FileDescriptor::reset()
{
    if (m_descriptor >= 0) {
        ::close(m_descriptor);
        m_descriptor = -1;
    }
}

} // namespace usk

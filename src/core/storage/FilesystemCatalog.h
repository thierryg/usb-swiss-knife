/// @file FilesystemCatalog.h
/// Description of the file systems and of their options.
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/common/Result.h"

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>

#include <functional>
#include <optional>

namespace usk {

/// Values of the options of a file system: {"cluster": "4096", "journal": "no"}.
using OptionValues = QMap<QString, QString>;

/// One option of a file system. The interface builds its form from this description, and the
/// helper validates the received values against it, so no free text reaches a command line.
struct FormatOption
{
    enum class Kind { Choice, Switch, Number, Hexadecimal };
    struct Choice
    {
        QString value;
        QString text{};
    };

    QString id;
    Message title{};
    Kind kind{Kind::Choice};
    QString defaultValue{};
    QList<Choice> choices{};
    int minimum{0};
    int maximum{0};
    /// Converts a value to arguments of the command. Not called for the default value.
    std::function<QStringList(const QString& value, int sectorSize)> arguments{};
};

/// A file system that the application can create.
struct Filesystem
{
    QString id;      ///< Name of the type for the kernel: "vfat", "ext4"...
    QString name;    ///< Displayed name.
    QString program; ///< Such as "mkfs.ext4".
    Message summary{};
    int labelLength{0};
    bool uppercaseLabel{false};
    quint64 minimumSize{0};
    quint64 maximumFileSize{0}; ///< Zero when there is no practical limit.
    bool posixOwner{false};     ///< Files have an owner, so the root directory needs one.
    QString gptType{};
    QString mbrType{};
    QStringList baseArguments{};
    QStringList wholeDiskArguments{}; ///< Added when there is no partition table.
    QString labelOption{};
    QList<FormatOption> options{};
};

class FilesystemCatalog
{
public:
    [[nodiscard]] static const QList<Filesystem>& all();
    [[nodiscard]] static const Filesystem* find(const QString& id);

    /// Verifies the label and the options.
    [[nodiscard]] static Status validate(const Filesystem& filesystem, const QString& label,
                                         const OptionValues& options, quint64 size);

    /// Command that creates the file system.
    [[nodiscard]] static ProcessRequest formatCommand(const Filesystem& filesystem, const QString& node,
                                                      const QString& label, const OptionValues& options, int sectorSize,
                                                      bool wholeDisk);

    /// A label that the file system accepts, as close as possible to the requested one.
    [[nodiscard]] static QString normalizeLabel(const Filesystem& filesystem, const QString& label);
};

} // namespace usk

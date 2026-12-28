/// @file FileManagers.h
/// Choice of the file manager that opens the volumes.
#pragma once

#include "gui/AppModel.h"

namespace usk {

/// A graphical file manager.
struct FileManager
{
    QString program; ///< Name of the executable, or an absolute path selected by the user.
    QString name;
};

/// Finds the file managers and opens directories with the selected one.
class FileManagers
{
public:
    /// Known file managers that are installed.
    [[nodiscard]] static QList<FileManager> installed(const IProcessRunner& runner);
    /// Name to display for a program, even when it is not a known file manager.
    [[nodiscard]] static QString displayName(const QString& program);

    /// Selected program. Empty: the one of the desktop.
    [[nodiscard]] static QString selected();
    static void select(const QString& program);

    /// Opens a directory, without waiting for the end of the program.
    [[nodiscard]] static Status open(const Services& services, const QString& directory);
};

} // namespace usk

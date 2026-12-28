#include "gui/FileManagers.h"

#include <QFileInfo>
#include <QSettings>

#include <algorithm>

namespace usk {

namespace {

constexpr auto Setting = "fileManager";

const QList<FileManager>& known()
{
    static const QList<FileManager> list{
        {"nautilus", "Nautilus (GNOME)"},  {"nemo", "Nemo (Cinnamon)"},
        {"dolphin", "Dolphin (KDE)"},      {"thunar", "Thunar (Xfce)"},
        {"caja", "Caja (MATE)"},           {"pcmanfm-qt", "PCManFM-Qt (LXQt)"},
        {"pcmanfm", "PCManFM (LXDE)"},     {"io.elementary.files", "Files (elementary OS)"},
        {"cosmic-files", "COSMIC Files"},  {"krusader", "Krusader"},
        {"doublecmd", "Double Commander"},
    };
    return list;
}

} // namespace

QList<FileManager> FileManagers::installed(const IProcessRunner& runner)
{
    QList<FileManager> list;
    std::ranges::copy_if(known(), std::back_inserter(list),
                         [&](const FileManager& item) { return !runner.findExecutable(item.program).isEmpty(); });
    return list;
}

QString FileManagers::displayName(const QString& program)
{
    const auto item = std::ranges::find(known(), program, &FileManager::program);
    return item != known().end() ? item->name : QFileInfo(program).fileName();
}

QString FileManagers::selected()
{
    return QSettings().value(Setting).toString();
}

void FileManagers::select(const QString& program)
{
    QSettings().setValue(Setting, program);
}

Status FileManagers::open(const Services& services, const QString& directory)
{
    const auto choice = selected();
    const auto program = choice.isEmpty() ? QString("xdg-open") : choice;
    const QFileInfo file(program);
    const auto path = !file.isAbsolute()                     ? services.runner.findExecutable(program)
                      : file.isFile() && file.isExecutable() ? program
                                                             : QString();
    if (path.isEmpty()) {
        return fail(ErrorCode::NotFound, {USK_TEXT("The program %1 is not installed."), {program}});
    }
    if (!services.launch(path, {directory})) {
        return fail(ErrorCode::Process, {USK_TEXT("The program %1 could not be started."), {program}});
    }
    return {};
}

} // namespace usk

/// @file SettingsPage.h
#pragma once

#include "core/common/ProcessRunner.h"
#include "gui/widgets/Widgets.h"

namespace usk {

/// Appearance, language, file manager and history.
class SettingsPage final : public ScrollPage
{
    Q_OBJECT

public:
    explicit SettingsPage(const IProcessRunner& runner, QWidget* parent = nullptr);

signals:
    void themeChanged();
    void languageChanged();

private:
    [[nodiscard]] QWidget* createFileManager(const IProcessRunner& runner);
};

} // namespace usk

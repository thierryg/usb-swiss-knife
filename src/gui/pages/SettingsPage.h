/// @file SettingsPage.h
#pragma once

#include "gui/widgets/Widgets.h"

namespace usk {

/// Appearance, language and history.
class SettingsPage final : public ScrollPage
{
    Q_OBJECT

public:
    explicit SettingsPage(QWidget* parent = nullptr);

signals:
    void themeChanged();
    void languageChanged();
};

} // namespace usk

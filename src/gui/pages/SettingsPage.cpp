#include "gui/pages/SettingsPage.h"

#include "gui/Languages.h"
#include "gui/Theme.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QSettings>

namespace usk {

SettingsPage::SettingsPage(QWidget* parent) : ScrollPage(tr("Settings"), {}, parent)
{
    auto* appearance = new Card(tr("Appearance"));
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto* theme = new CalmComboBox;
    theme->setObjectName("theme");
    theme->addItems({tr("Same as the desktop"), tr("Light"), tr("Dark")});
    theme->setCurrentIndex(static_cast<int>(Theme::savedMode()));
    auto* language = new CalmComboBox;
    language->setObjectName("language");
    for (const auto& item : Languages::all()) {
        language->addItem(item.name, item.code);
    }
    language->setCurrentIndex(language->findData(Languages::current()));
    form->addRow(tr("Theme"), theme);
    form->addRow(tr("Language"), language);
    appearance->body()->addLayout(form);
    body()->addWidget(appearance);

    auto* privacy = new Card(tr("Privacy"));
    auto* history = new QCheckBox(tr("Remember the connected devices, to detect the ones that change"));
    history->setChecked(QSettings().value("history", true).toBool());
    privacy->body()->addWidget(history);
    privacy->body()->addWidget(mutedLabel(tr("The history stays on this computer.")));
    body()->addWidget(privacy);

    body()->addStretch();

    connect(theme, &QComboBox::activated, this, [this](int index) {
        Theme::saveMode(static_cast<ThemeMode>(index));
        emit themeChanged();
    });
    connect(language, &QComboBox::activated, this, [this, language] {
        QSettings().setValue("language", language->currentData());
        emit languageChanged();
    });
    connect(history, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue("history", on); });
}

} // namespace usk

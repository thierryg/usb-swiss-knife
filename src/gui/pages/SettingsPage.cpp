#include "gui/pages/SettingsPage.h"

#include "gui/FileManagers.h"
#include "gui/Languages.h"
#include "gui/Theme.h"

#include <QCheckBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QSettings>

namespace usk {

SettingsPage::SettingsPage(const IProcessRunner& runner, QWidget* parent) : ScrollPage(tr("Settings"), {}, parent)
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

    body()->addWidget(createFileManager(runner));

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

QWidget* SettingsPage::createFileManager(const IProcessRunner& runner)
{
    auto* card = new Card(tr("File manager"), tr("Program that opens the volumes of the drives."));
    auto* choice = new CalmComboBox;
    choice->setObjectName("fileManager");
    choice->setAccessibleName(tr("File manager"));
    choice->addItem(tr("Same as the desktop"), QString());
    for (const auto& item : FileManagers::installed(runner)) {
        choice->addItem(item.name, item.program);
    }
    choice->addItem(tr("Other program…"));
    const int other = choice->count() - 1;
    // Shows the saved program, even if it is not in the list or not installed anymore.
    const auto show = [choice] {
        const auto program = FileManagers::selected();
        int index = program.isEmpty() ? 0 : choice->findData(program);
        if (index < 0) {
            choice->addItem(FileManagers::displayName(program), program);
            index = choice->count() - 1;
            choice->setItemData(index, program, Qt::ToolTipRole);
        }
        choice->setCurrentIndex(index);
    };
    show();
    card->body()->addWidget(choice);
    connect(choice, &QComboBox::activated, this, [this, choice, other, show](int index) {
        if (index != other) {
            FileManagers::select(choice->itemData(index).toString());
            return;
        }
        const auto path = QFileDialog::getOpenFileName(this, tr("Select a file manager"), "/usr/bin");
        if (!path.isEmpty()) {
            if (QFileInfo(path).isExecutable()) {
                FileManagers::select(path);
            } else {
                showError(this, {ErrorCode::InvalidArgument, {USK_TEXT("%1 is not a program."), {path}}});
            }
        }
        show();
    });
    return card;
}

} // namespace usk

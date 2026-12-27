#include "gui/dialogs/AboutDialog.h"

#include "gui/widgets/Widgets.h"

#include <QFile>
#include <QPlainTextEdit>

namespace usk {

AboutDialog::AboutDialog(QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("About"));
    resize(660, 520);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 20, 20, 16);
    layout->setSpacing(10);
    auto* name = textLabel(QString("USB Swiss Knife %1").arg(USK_VERSION));
    name->setObjectName("pageTitle");
    auto* header = new QHBoxLayout;
    header->setSpacing(14);
    header->addWidget(logoLabel(56));
    header->addWidget(name, 1);
    layout->addLayout(header);
    layout->addWidget(mutedLabel(tr("Toolbox for the USB devices of Linux computers.")));
    auto* source = linkLabel(QString("%1 <a href=\"%2\">%2</a>").arg(tr("Source code:").toHtmlEscaped(), USK_HOMEPAGE));
    source->setObjectName("homepage");
    source->setTextInteractionFlags(Qt::TextBrowserInteraction | Qt::LinksAccessibleByKeyboard);
    layout->addWidget(source);

    auto* title = textLabel(tr("License (MIT)"));
    title->setObjectName("cardTitle");
    layout->addWidget(title);
    auto* license = new QPlainTextEdit;
    license->setObjectName("license");
    license->setReadOnly(true);
    license->setAccessibleName(title->text());
    QFile file(":/usb-swiss-knife/LICENSE");
    if (file.open(QIODevice::ReadOnly)) {
        license->setPlainText(QString::fromUtf8(file.readAll()));
    }
    layout->addWidget(license, 1);

    auto* close = new QPushButton(tr("Close"));
    close->setObjectName("close");
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    layout->addWidget(close, 0, Qt::AlignRight);
    close->setFocus();
}

} // namespace usk

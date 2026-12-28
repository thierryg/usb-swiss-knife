#include "gui/MainWindow.h"

#include "gui/Theme.h"
#include "gui/dialogs/AboutDialog.h"
#include "gui/pages/BootPage.h"
#include "gui/pages/CameraPage.h"
#include "gui/pages/DevicesPage.h"
#include "gui/pages/ForensicsPage.h"
#include "gui/pages/PeripheralPages.h"
#include "gui/pages/SecurityPage.h"
#include "gui/pages/SettingsPage.h"
#include "gui/pages/StoragePage.h"
#include "gui/widgets/Widgets.h"

#include <QCloseEvent>
#include <QListWidget>
#include <QSettings>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>

#include <chrono>

namespace usk {

using namespace std::chrono_literals;

MainWindow::MainWindow(AppModel& model, QWidget* parent) : QMainWindow(parent)
{
    setWindowTitle("USB Swiss Knife");
    setMinimumSize(480, 420);
    auto* central = new QWidget;
    central->setObjectName("page");
    auto* columns = new QHBoxLayout(central);
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(0);
    m_sidebar = createSidebar();
    columns->addWidget(m_sidebar);
    auto* main = new QVBoxLayout;
    main->setSpacing(0);
    m_stack = new QStackedWidget;
    main->addWidget(m_stack, 1);
    m_message = mutedLabel({});
    m_message->setContentsMargins(24, 8, 24, 8);
    m_message->hide();
    main->addWidget(m_message);
    columns->addLayout(main, 1);
    setCentralWidget(central);

    auto* devices = new DevicesPage(model);
    auto* security = new SecurityPage(model);
    auto* settings = new SettingsPage(model.services().runner);
    addPage("devices", tr("Devices"), devices);
    addPage("storage", tr("Drives"), new StoragePage(model));
    addPage("boot", tr("Bootable drive"), new BootPage(model));
    addPage("scan", tr("Data recovery"), new ForensicsPage(model));
    addPage("camera", tr("Cameras"), new CameraPage(model));
    addPage("audio", tr("Sound"), new AudioPage(model));
    addPage("printer", tr("Printers, scanners"), new PrintScanPage(model));
    addPage("phone", tr("Telephones"), new PhonePage(model));
    addPage("serial", tr("Serial, input"), new SerialPage(model));
    addPage("security", tr("Security"), security);
    addPage("settings", tr("Settings"), settings);
    connect(m_navigation, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);
    connect(devices, &DevicesPage::toolRequested, this, &MainWindow::showPage);
    connect(security, &SecurityPage::deviceRequested, this, [this, devices](const QString& id) {
        showPage("devices");
        devices->select(id);
    });
    connect(settings, &SettingsPage::themeChanged, this, &MainWindow::themeChanged);
    connect(settings, &SettingsPage::languageChanged, this, &MainWindow::languageChanged);
    connect(&model, &AppModel::connected, this,
            [this](const QString& name) { showMessage(tr("Connected: %1").arg(name)); });
    connect(new QShortcut(QKeySequence::Quit, this), &QShortcut::activated, this, &QWidget::close);
    connect(new QShortcut(QKeySequence::Refresh, this), &QShortcut::activated, &model, &AppModel::refresh);
    m_navigation->setCurrentRow(0);
    if (!restoreGeometry(QSettings().value("geometry").toByteArray())) {
        resize(1180, 800);
    }
}

QWidget* MainWindow::createSidebar()
{
    auto* sidebar = new QFrame;
    sidebar->setObjectName("sidebar");
    auto* layout = new QVBoxLayout(sidebar);
    layout->setContentsMargins(0, 16, 0, 12);
    layout->setSpacing(12);
    m_brand = new QLabel("USB Swiss Knife");
    m_brand->setObjectName("cardTitle");
    auto* brand = new QHBoxLayout;
    brand->setContentsMargins(16, 0, 8, 0);
    brand->setSpacing(8);
    brand->addWidget(logoLabel(28));
    brand->addWidget(m_brand, 1);
    layout->addLayout(brand);
    m_navigation = new QListWidget;
    m_navigation->setObjectName("navigation");
    m_navigation->setIconSize({20, 20});
    m_navigation->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_navigation->setAccessibleName(tr("Navigation"));
    layout->addWidget(m_navigation, 1);
    m_about = iconButton("about", tr("About"), tr("About"));
    m_about->setObjectName("about");
    m_about->setIconSize({20, 20});
    m_about->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(m_about, &QToolButton::clicked, this, [this] { AboutDialog(this).exec(); });
    auto* bottom = new QHBoxLayout;
    bottom->setContentsMargins(8, 0, 8, 0);
    bottom->addWidget(m_about);
    layout->addLayout(bottom);
    return sidebar;
}

void MainWindow::addPage(const QString& id, const QString& title, QWidget* page)
{
    m_ids << id;
    m_titles << title;
    auto* item = new QListWidgetItem(Theme::icon(id), title, m_navigation);
    item->setToolTip(title);
    m_stack->addWidget(page);
}

void MainWindow::showPage(const QString& id)
{
    if (const auto index = m_ids.indexOf(id); index >= 0) {
        m_navigation->setCurrentRow(static_cast<int>(index));
    }
}

QString MainWindow::currentPage() const
{
    return m_ids.value(m_stack->currentIndex());
}

QWidget* MainWindow::page(const QString& id) const
{
    return m_stack->widget(static_cast<int>(m_ids.indexOf(id)));
}

void MainWindow::present()
{
    show();
    setWindowState(windowState() & ~Qt::WindowMinimized);
    raise();
    activateWindow();
}

void MainWindow::showMessage(const QString& text)
{
    m_message->setText(text);
    m_message->show();
    QTimer::singleShot(8s, m_message, [this, text] {
        if (m_message->text() == text) {
            m_message->hide();
        }
    });
}

void MainWindow::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    const bool compact = event->size().width() < 860;
    m_sidebar->setFixedWidth(compact ? 60 : 215);
    m_brand->setVisible(!compact);
    m_about->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    for (int i = 0; i < m_navigation->count(); ++i) {
        m_navigation->item(i)->setText(compact ? QString() : m_titles.at(i));
    }
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    QSettings().setValue("geometry", saveGeometry());
    QMainWindow::closeEvent(event);
}

} // namespace usk

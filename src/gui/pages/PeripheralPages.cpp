#include "gui/pages/PeripheralPages.h"

#include "core/common/FileSystem.h"
#include "gui/Async.h"
#include "gui/Theme.h"
#include "gui/pages/CameraPage.h"
#include "gui/widgets/RecorderPanel.h"

#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QPlainTextEdit>
#include <QTemporaryFile>
#include <QTreeWidget>

namespace usk {
namespace {

QFormLayout* createForm()
{
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    return form;
}

/// Page with the colors, the gray levels, thin lines and the margins.
void drawTestPage(const QString& path)
{
    QPdfWriter writer(path);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setResolution(300);
    writer.setTitle("USB Swiss Knife");
    QPainter painter(&writer);
    const int width = writer.width();
    const int height = writer.height();
    painter.setPen(QPen(Qt::black, 4));
    painter.drawRect(0, 0, width - 1, height - 1);
    painter.setFont(QFont("sans-serif", 22));
    painter.drawText(QRect(0, 100, width, 200), Qt::AlignCenter, "USB Swiss Knife");
    const QList<QColor> colors{Qt::cyan, Qt::magenta, Qt::yellow, Qt::black, Qt::red, Qt::green, Qt::blue};
    const int cell = width / static_cast<int>(colors.size() + 1);
    for (int i = 0; i < colors.size(); ++i) {
        painter.fillRect(cell / 2 + i * cell, 450, cell, 400, colors[i]);
        painter.fillRect(cell / 2 + i * cell, 950, cell, 300, QColor::fromHsv(0, 0, 255 * i / 6));
    }
    for (int i = 1; i <= 12; ++i) {
        painter.setPen(QPen(Qt::black, i));
        painter.drawLine(cell / 2, 1400 + i * 50, width - cell / 2, 1400 + i * 50);
    }
    painter.setPen(Qt::black);
    for (int i = 0; i < 6; ++i) {
        painter.setFont(QFont("serif", 6 + 2 * i));
        painter.drawText(cell / 2, 2250 + i * 130,
                         QString("%1 pt – The quick brown fox jumps over the lazy dog").arg(6 + 2 * i));
    }
}

} // namespace

AudioPage::AudioPage(AppModel& model, QWidget* parent)
    : ScrollPage(tr("Sound"), tr("Records a microphone, plays the recording, and tests the loudspeakers."), parent),
      m_model(model)
{
    auto* test = new Card(tr("Test"));
    test->body()->addWidget(new RecorderPanel(model));
    body()->addWidget(test);
    auto* card = new Card(tr("Supported formats"));
    m_modes = new QTreeWidget;
    m_modes->setObjectName("audioModes");
    m_modes->setHeaderLabels({tr("Sound card"), tr("Channels"), tr("Rates"), tr("USB port")});
    m_modes->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_modes->setMinimumHeight(260);
    card->body()->addWidget(m_modes);
    body()->addWidget(card);
    body()->addStretch();
    connect(&model, &AppModel::changed, this, &AudioPage::reload);
    reload();
}

void AudioPage::reload()
{
    m_modes->clear();
    for (const auto& card : m_model.services().audio.cards()) {
        auto* parent = new QTreeWidgetItem(m_modes, {card.name, {}, {}, card.usbId});
        const auto add = [&](const QString& title, const QList<AudioMode>& modes) {
            for (const auto& mode : modes) {
                QStringList rates;
                for (const int rate : mode.rates) {
                    rates << QString::number(rate);
                }
                new QTreeWidgetItem(
                    parent, {title + " · " + mode.format, QString::number(mode.channels), rates.join(", ") + " Hz"});
            }
        };
        add(tr("Playback"), card.playback);
        add(tr("Recording"), card.capture);
    }
    m_modes->expandAll();
}

PrintScanPage::PrintScanPage(AppModel& model, QWidget* parent)
    : ScrollPage(tr("Printers and scanners"), tr("Prints a test page and scans a document."), parent), m_model(model)
{
    auto* printer = new Card(tr("Printer"));
    m_printers = new CalmComboBox;
    m_printers->setObjectName("printers");
    printer->body()->addWidget(m_printers);
    auto* find = new QPushButton(tr("Search for printers"));
    find->setObjectName("searchPrinters");
    m_print = primaryButton(tr("Print a test page"));
    m_print->setObjectName("printTest");
    printer->body()->addWidget(buttonRow({find, m_print}));
    m_printStatus = mutedLabel({});
    printer->body()->addWidget(m_printStatus);
    body()->addWidget(printer);

    auto* scanner = new Card(tr("Scanner"));
    auto* form = createForm();
    m_scanners = new CalmComboBox;
    m_scanners->setObjectName("scanners");
    m_modes = new CalmComboBox;
    m_resolutions = new CalmComboBox;
    m_sources = new CalmComboBox;
    form->addRow(tr("Scanner"), m_scanners);
    form->addRow(tr("Mode"), m_modes);
    form->addRow(tr("Resolution"), m_resolutions);
    form->addRow(tr("Source"), m_sources);
    scanner->body()->addLayout(form);
    auto* search = new QPushButton(tr("Search for scanners"));
    search->setObjectName("searchScanners");
    m_scan = primaryButton(tr("Scan"));
    m_scan->setObjectName("scan");
    m_save = new QPushButton(tr("Save…"));
    scanner->body()->addWidget(buttonRow({search, m_scan, m_save}));
    m_scanStatus = mutedLabel({});
    m_scanStatus->setObjectName("scanStatus");
    scanner->body()->addWidget(m_scanStatus);
    m_preview = new PreviewView;
    m_preview->hide();
    scanner->body()->addWidget(m_preview);
    body()->addWidget(scanner);
    body()->addStretch();
    m_print->setEnabled(false);
    m_scan->setEnabled(false);
    m_save->setEnabled(false);

    connect(find, &QPushButton::clicked, this, &PrintScanPage::searchPrinters);
    connect(m_print, &QPushButton::clicked, this, &PrintScanPage::printTest);
    connect(search, &QPushButton::clicked, this, &PrintScanPage::searchScanners);
    connect(m_scanners, &QComboBox::activated, this, &PrintScanPage::showScannerOptions);
    connect(m_scan, &QPushButton::clicked, this, &PrintScanPage::scan);
    connect(m_save, &QPushButton::clicked, this, [this] {
        const auto path =
            QFileDialog::getSaveFileName(this, tr("Save the document"), "scan.png", tr("Images (*.png *.jpg)"));
        if (!path.isEmpty() && !m_preview->image().save(path)) {
            showError(this, {ErrorCode::Io, {USK_TEXT("Cannot create the file %1."), {path}}});
        }
    });
}

void PrintScanPage::searchPrinters()
{
    m_printStatus->setText(tr("Searching…"));
    runAsync(
        this, [&runner = m_model.services().runner] { return PrinterManager(runner).queues(); },
        [this](const Result<QList<PrinterQueue>>& queues) {
            m_printers->clear();
            m_print->setEnabled(queues && !queues->isEmpty());
            if (!queues) {
                m_printStatus->setText(queues.error().localized());
                return;
            }
            for (const auto& queue : *queues) {
                m_printers->addItem(QString("%1 – %2%3").arg(queue.name, queue.state, queue.isUsb() ? " (USB)" : ""),
                                    queue.name);
                if (queue.isDefault) {
                    m_printers->setCurrentIndex(m_printers->count() - 1);
                }
            }
            m_printStatus->setText(
                queues->isEmpty() ? tr("No printer is configured. Add it in the settings of the system.") : QString());
        });
}

void PrintScanPage::printTest()
{
    QTemporaryFile file(QDir::tempPath() + "/usb-swiss-knife-XXXXXX.pdf");
    if (!file.open()) {
        return;
    }
    file.setAutoRemove(false);
    const auto path = file.fileName();
    file.close();
    drawTestPage(path);
    m_print->setEnabled(false);
    runAsync(
        this,
        [&runner = m_model.services().runner, queue = m_printers->currentData().toString(), path] {
            auto job = PrinterManager(runner).print(queue, path); // lp copies the file.
            QFile::remove(path);
            return job;
        },
        [this](const Result<QString>& job) {
            m_print->setEnabled(true);
            m_printStatus->setText(job ? tr("Sent to the printer: %1").arg(*job) : job.error().localized());
        });
}

void PrintScanPage::searchScanners()
{
    m_scanStatus->setText(tr("Searching… This can take a minute."));
    runAsync(
        this, [&runner = m_model.services().runner] { return ScannerManager(runner).devices(); },
        [this](const Result<QList<ScannerDevice>>& devices) {
            m_scanners->clear();
            if (!devices) {
                m_scanStatus->setText(devices.error().localized());
                return;
            }
            for (const auto& device : *devices) {
                m_scanners->addItem(device.label.isEmpty() ? device.name : device.label, device.name);
            }
            m_scanStatus->setText(devices->isEmpty() ? tr("No scanner was found.") : QString());
            if (!devices->isEmpty()) {
                showScannerOptions();
            }
        });
}

void PrintScanPage::showScannerOptions()
{
    m_scan->setEnabled(false);
    runAsync(
        this,
        [&runner = m_model.services().runner, device = m_scanners->currentData().toString()] {
            return ScannerManager(runner).options(device);
        },
        [this](const Result<ScannerOptions>& options) {
            if (!options) {
                m_scanStatus->setText(options.error().localized());
                return;
            }
            m_modes->clear();
            m_modes->addItems(options->modes);
            m_sources->clear();
            m_sources->addItems(options->sources);
            m_resolutions->clear();
            for (const int resolution : options->resolutions) {
                m_resolutions->addItem(tr("%1 dpi").arg(resolution), resolution);
            }
            m_resolutions->setCurrentIndex(std::max(0, m_resolutions->findData(300)));
            m_scan->setEnabled(true);
        });
}

void PrintScanPage::scan()
{
    m_scan->setEnabled(false);
    m_scanStatus->setText(tr("Scanning…"));
    runAsync(
        this,
        [&runner = m_model.services().runner, device = m_scanners->currentData().toString(),
         mode = m_modes->currentText(), resolution = m_resolutions->currentData().toInt(),
         source = m_sources->currentText()] { return ScannerManager(runner).scan(device, mode, resolution, source); },
        [this](const Result<QByteArray>& scanned) {
            m_scan->setEnabled(true);
            const auto image = scanned ? QImage::fromData(*scanned) : QImage();
            m_scanStatus->setText(!scanned         ? scanned.error().localized()
                                  : image.isNull() ? tr("The scanner sent an image that cannot be read.")
                                                   : tr("%1 × %2 pixels").arg(image.width()).arg(image.height()));
            if (!image.isNull()) {
                m_preview->setImage(image);
                m_preview->show();
                m_save->setEnabled(true);
            }
        });
}

PhonePage::PhonePage(AppModel& model, QWidget* parent)
    : ScrollPage(tr("Telephones"), tr("Android and Apple telephones and tablets."), parent), m_model(model)
{
    auto* card = new Card;
    m_phones = new CalmComboBox;
    m_phones->setObjectName("phones");
    m_phones->setAccessibleName(tr("Telephone"));
    card->body()->addWidget(m_phones);
    auto* find = primaryButton(tr("Search for telephones"));
    find->setObjectName("searchPhones");
    m_pair = new QPushButton(tr("Pair"));
    m_screenshot = new QPushButton(tr("Screenshot"));
    m_screenshot->setObjectName("screenshot");
    m_install = new QPushButton(tr("Install an application (APK)…"));
    card->body()->addWidget(buttonRow({find, m_pair, m_screenshot, m_install}));
    m_help = mutedLabel(
        tr("Android: enable “USB debugging” in the developer options, then accept the key of the computer on "
           "the screen. Apple: unlock the device and choose “Trust this computer”."));
    m_help->setObjectName("phoneHelp");
    card->body()->addWidget(m_help);
    body()->addWidget(card);
    auto* details = new Card(tr("Details"));
    m_details = new QTreeWidget;
    m_details->setObjectName("phoneDetails");
    m_details->setHeaderLabels({tr("Property"), tr("Value")});
    m_details->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_details->setMinimumHeight(260);
    details->body()->addWidget(m_details);
    m_preview = new PreviewView;
    m_preview->hide();
    details->body()->addWidget(m_preview);
    body()->addWidget(details);
    body()->addStretch();
    connect(find, &QPushButton::clicked, this, &PhonePage::search);
    connect(m_phones, &QComboBox::activated, this, &PhonePage::showPhone);
    connect(m_screenshot, &QPushButton::clicked, this, &PhonePage::takeScreenshot);
    connect(m_install, &QPushButton::clicked, this, &PhonePage::installPackage);
    connect(m_pair, &QPushButton::clicked, this, &PhonePage::pair);
    showPhone();
}

bool PhonePage::isApple() const
{
    return m_phones->currentData().toStringList().value(0) == "apple";
}

QString PhonePage::identifier() const
{
    return m_phones->currentData().toStringList().value(1);
}

void PhonePage::search()
{
    struct Found
    {
        Result<QList<AdbDevice>> android;
        Result<QStringList> apple;
    };
    m_help->setText(tr("Searching…"));
    runAsync(
        this,
        [&runner = m_model.services().runner] {
            return Found{AndroidBridge(runner).devices(), AppleBridge(runner).devices()};
        },
        [this](const Found& found) {
            m_phones->clear();
            QStringList problems;
            if (found.android) {
                for (const auto& device : *found.android) {
                    m_phones->addItem(
                        QString("%1 – %2").arg(device.model.isEmpty() ? device.serial : device.model, device.state),
                        QStringList{"android", device.serial});
                }
            } else {
                problems << "Android: " + found.android.error().localized();
            }
            if (found.apple) {
                for (const auto& device : *found.apple) {
                    m_phones->addItem("Apple – " + device, QStringList{"apple", device});
                }
            } else {
                problems << "Apple: " + found.apple.error().localized();
            }
            if (m_phones->count() == 0) {
                problems << tr("No telephone was found.");
            }
            m_help->setText(problems.join(u'\n'));
            showPhone();
        });
}

void PhonePage::showPhone()
{
    m_details->clear();
    const bool selected = !identifier().isEmpty();
    m_pair->setEnabled(selected && isApple());
    m_screenshot->setEnabled(selected && !isApple());
    m_install->setEnabled(selected && !isApple());
    if (!selected) {
        return;
    }
    runAsync(
        this,
        [&runner = m_model.services().runner, id = identifier(), apple = isApple()] {
            return apple ? AppleBridge(runner).describe(id) : AndroidBridge(runner).describe(id);
        },
        [this](const Result<DeviceReport>& report) {
            if (!report) {
                m_help->setText(report.error().localized());
                return;
            }
            for (const auto& section : *report) {
                auto* parent = new QTreeWidgetItem(m_details, {section.title.localized()});
                for (const auto& row : section.rows) {
                    new QTreeWidgetItem(parent, {row.name.localized(), row.value});
                }
            }
            m_details->expandAll();
        });
}

void PhonePage::takeScreenshot()
{
    runAsync(
        this, [&runner = m_model.services().runner, id = identifier()] { return AndroidBridge(runner).screenshot(id); },
        [this](const Result<QByteArray>& picture) {
            if (!picture) {
                m_help->setText(picture.error().localized());
                return;
            }
            m_preview->setImage(QImage::fromData(*picture));
            m_preview->show();
        });
}

void PhonePage::installPackage()
{
    const auto path = QFileDialog::getOpenFileName(this, tr("Select an application"), {}, "APK (*.apk)");
    if (path.isEmpty()) {
        return;
    }
    m_help->setText(tr("Installing…"));
    runAsync(
        this,
        [&runner = m_model.services().runner, id = identifier(), path] {
            return AndroidBridge(runner).install(id, path);
        },
        [this](const Status& status) {
            m_help->setText(status ? tr("The application is installed.") : status.error().localized());
        });
}

void PhonePage::pair()
{
    runAsync(
        this, [&runner = m_model.services().runner, id = identifier()] { return AppleBridge(runner).pair(id); },
        [this](const Status& status) {
            m_help->setText(status ? tr("The computer is trusted.") : status.error().localized());
            showPhone();
        });
}

InputTester::InputTester(QWidget* parent) : QWidget(parent)
{
    setObjectName("inputTester");
    setMinimumHeight(120);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAccessibleName(tr("Test of the keys and the buttons"));
}

void InputTester::display(const QString& text)
{
    m_text = tr("%1: %2").arg(++m_count).arg(text);
    setAccessibleDescription(m_text);
    update();
}

bool InputTester::event(QEvent* event)
{
    switch (event->type()) {
    case QEvent::ShortcutOverride:
        event->accept();
        return true; // The shortcuts are tested too.
    case QEvent::KeyPress: {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) {
            break; // Tab leaves the area, for the users without a mouse.
        }
        auto name = QKeySequence(key->key()).toString(QKeySequence::NativeText);
        for (auto& character : name) {
            character = character.isPrint() ? character : QChar(u'?');
        }
        display(tr("key %1, code %2").arg(name).arg(key->nativeScanCode()));
        return true;
    }
    case QEvent::MouseButtonPress: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        setFocus();
        display(tr("mouse button %1")
                    .arg(mouse->button() == Qt::LeftButton     ? tr("left")
                         : mouse->button() == Qt::RightButton  ? tr("right")
                         : mouse->button() == Qt::MiddleButton ? tr("middle")
                                                               : QString::number(mouse->button())));
        return true;
    }
    case QEvent::Wheel: {
        const auto* wheel = static_cast<QWheelEvent*>(event);
        display(tr("wheel %1").arg(wheel->angleDelta().y() != 0 ? wheel->angleDelta().y() : wheel->angleDelta().x()));
        event->accept();
        return true;
    }
    default:
        break;
    }
    return QWidget::event(event);
}

void InputTester::focusInEvent(QFocusEvent* event)
{
    QWidget::focusInEvent(event);
    update();
}

void InputTester::focusOutEvent(QFocusEvent* event)
{
    QWidget::focusOutEvent(event);
    update();
}

void InputTester::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const auto& colors = Theme::colors();
    painter.setPen(hasFocus() ? colors.accent : colors.border);
    painter.setBrush(colors.raised);
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
    painter.setPen(m_text.isEmpty() ? colors.muted : colors.text);
    painter.drawText(rect().adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap,
                     m_text.isEmpty() ? tr("Click here, then press the keys, the buttons and the wheel.") : m_text);
}

SerialPage::SerialPage(AppModel& model, QWidget* parent)
    : ScrollPage(tr("Serial ports and input"),
                 tr("Terminal for the serial adapters and the boards, and test of the keyboards and mice."), parent)
{
    auto* card = new Card(tr("Serial terminal"));
    auto* form = createForm();
    m_ports = new CalmComboBox;
    m_ports->setObjectName("ports");
    m_rate = new CalmComboBox;
    for (const int rate : SerialPort::baudRates()) {
        m_rate->addItem(QString::number(rate), rate);
    }
    m_rate->setCurrentIndex(m_rate->findData(115200));
    m_parity = new CalmComboBox;
    m_parity->addItem("8N1", static_cast<int>(SerialSettings::Parity::None));
    m_parity->addItem("8E1", static_cast<int>(SerialSettings::Parity::Even));
    m_parity->addItem("8O1", static_cast<int>(SerialSettings::Parity::Odd));
    m_ending = new CalmComboBox;
    m_ending->addItem("CR LF", "\r\n");
    m_ending->addItem("LF", "\n");
    m_ending->addItem("CR", "\r");
    m_ending->addItem(tr("nothing"), "");
    form->addRow(tr("Port"), m_ports);
    form->addRow(tr("Speed (baud)"), m_rate);
    form->addRow(tr("Format"), m_parity);
    form->addRow(tr("End of line"), m_ending);
    card->body()->addLayout(form);
    m_hexadecimal = new QCheckBox(tr("Display hexadecimal"));
    m_open = primaryButton(tr("Open"));
    m_open->setObjectName("openPort");
    card->body()->addWidget(buttonRow({m_open, m_hexadecimal}));
    m_status = mutedLabel({});
    card->body()->addWidget(m_status);
    m_output = new QPlainTextEdit;
    m_output->setObjectName("terminal");
    m_output->setReadOnly(true);
    m_output->setMaximumBlockCount(5000);
    m_output->setMinimumHeight(200);
    m_output->setAccessibleName(tr("Received data"));
    card->body()->addWidget(m_output);
    m_input = new QLineEdit;
    m_input->setObjectName("terminalInput");
    m_input->setPlaceholderText(tr("Type a line and press Enter"));
    m_input->setEnabled(false);
    card->body()->addWidget(m_input);
    body()->addWidget(card);
    auto* input = new Card(tr("Keyboard and mouse"));
    input->body()->addWidget(new InputTester);
    body()->addWidget(input);
    body()->addStretch();
    connect(&model, &AppModel::changed, this, &SerialPage::reload);
    connect(m_open, &QPushButton::clicked, this, &SerialPage::toggle);
    connect(m_input, &QLineEdit::returnPressed, this, &SerialPage::send);
    connect(&m_port, &SerialPort::received, this, &SerialPage::append);
    connect(&m_port, &SerialPort::closed, this, [this] {
        m_open->setText(tr("Open"));
        m_input->setEnabled(false);
        m_status->setText(tr("The port was closed."));
    });
    reload();
}

QStringList SerialPage::ports(const QString& directory)
{
    QStringList list;
    for (const auto& name : QDir(directory).entryList({"ttyUSB*", "ttyACM*"}, QDir::System | QDir::Files)) {
        list << directory + '/' + name;
    }
    return list;
}

void SerialPage::reload()
{
    const auto selected = m_ports->currentText();
    m_ports->clear();
    m_ports->addItems(ports());
    m_ports->setCurrentIndex(std::max(0, m_ports->findText(selected)));
    m_open->setEnabled(m_ports->count() > 0 || m_port.isOpen());
    if (m_ports->count() == 0) {
        m_status->setText(tr("No serial port is connected."));
    } else if (!m_port.isOpen()) {
        m_status->clear();
    }
}

void SerialPage::toggle()
{
    if (m_port.isOpen()) {
        m_port.close();
        m_open->setText(tr("Open"));
        m_input->setEnabled(false);
        return;
    }
    SerialSettings settings;
    settings.baudRate = m_rate->currentData().toInt();
    settings.parity = static_cast<SerialSettings::Parity>(m_parity->currentData().toInt());
    if (const auto status = m_port.open(m_ports->currentText(), settings); !status) {
        m_status->setText(status.error().localized());
        return;
    }
    m_open->setText(tr("Close"));
    m_input->setEnabled(true);
    m_input->setFocus();
    m_status->setText(tr("The port is open."));
}

void SerialPage::send()
{
    const auto status = m_port.write(m_input->text().toUtf8() + m_ending->currentData().toString().toUtf8());
    if (!status) {
        m_status->setText(status.error().localized());
        return;
    }
    m_input->clear();
}

void SerialPage::append(const QByteArray& bytes)
{
    m_output->moveCursor(QTextCursor::End);
    m_output->insertPlainText(m_hexadecimal->isChecked() ? QString::fromLatin1(bytes.toHex(' ')) + ' '
                                                         : QString::fromUtf8(bytes).remove(u'\r'));
    m_output->moveCursor(QTextCursor::End);
}

} // namespace usk

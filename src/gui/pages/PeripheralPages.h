/// @file PeripheralPages.h
/// Pages for sound, printers, scanners, telephones, serial ports and input devices.
#pragma once

#include "core/devices/DeviceReport.h"
#include "core/devices/Phones.h"
#include "core/devices/PrintScan.h"
#include "core/devices/SerialPort.h"
#include "gui/AppModel.h"
#include "gui/widgets/Widgets.h"

class QCheckBox;
class QLineEdit;
class QPlainTextEdit;
class QTreeWidget;

namespace usk {

class PreviewView;

/// Microphones and loudspeakers.
class AudioPage final : public ScrollPage
{
    Q_OBJECT

public:
    explicit AudioPage(AppModel& model, QWidget* parent = nullptr);

private:
    void reload();
    AppModel& m_model;
    QTreeWidget* m_modes;
};

/// Test page and scanning.
class PrintScanPage final : public ScrollPage
{
    Q_OBJECT

public:
    explicit PrintScanPage(AppModel& model, QWidget* parent = nullptr);

private:
    void searchPrinters();
    void printTest();
    void searchScanners();
    void showScannerOptions();
    void scan();

    AppModel& m_model;
    QComboBox* m_printers;
    QPushButton* m_print;
    QLabel* m_printStatus;
    QComboBox* m_scanners;
    QComboBox* m_modes;
    QComboBox* m_resolutions;
    QComboBox* m_sources;
    QPushButton* m_scan;
    QPushButton* m_save;
    QLabel* m_scanStatus;
    PreviewView* m_preview;
};

/// Android and Apple devices.
class PhonePage final : public ScrollPage
{
    Q_OBJECT

public:
    explicit PhonePage(AppModel& model, QWidget* parent = nullptr);

private:
    void search();
    void showPhone();
    void takeScreenshot();
    void installPackage();
    void pair();
    [[nodiscard]] bool isApple() const;
    [[nodiscard]] QString identifier() const;

    AppModel& m_model;
    QComboBox* m_phones;
    QLabel* m_help;
    QTreeWidget* m_details;
    QPushButton* m_screenshot;
    QPushButton* m_install;
    QPushButton* m_pair;
    PreviewView* m_preview;
};

/// Area that shows the keys and the buttons that are pressed.
class InputTester final : public QWidget
{
    Q_OBJECT

public:
    explicit InputTester(QWidget* parent = nullptr);
    [[nodiscard]] QString text() const { return m_text; }

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    void display(const QString& text);
    QString m_text;
    int m_count{0};
};

/// Serial terminal, and test of the keyboards and mice.
class SerialPage final : public ScrollPage
{
    Q_OBJECT

public:
    explicit SerialPage(AppModel& model, QWidget* parent = nullptr);

    /// Serial ports of USB devices.
    [[nodiscard]] static QStringList ports(const QString& directory = "/dev");

private:
    void reload();
    void toggle();
    void send();
    void append(const QByteArray& data);

    SerialPort m_port;
    QComboBox* m_ports;
    QComboBox* m_rate;
    QComboBox* m_parity;
    QComboBox* m_ending;
    QCheckBox* m_hexadecimal;
    QPushButton* m_open;
    QPlainTextEdit* m_output;
    QLineEdit* m_input;
    QLabel* m_status;
};

} // namespace usk

/// @file DevicesPage.h
#pragma once

#include "gui/AppModel.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace usk {

/// Tree of the USB devices, with every detail of the selected one.
class DevicesPage final : public QWidget
{
    Q_OBJECT

public:
    explicit DevicesPage(AppModel& model, QWidget* parent = nullptr);

    void select(const QString& id);

signals:
    /// The user wants the page that tests this kind of device.
    void toolRequested(const QString& page);

private:
    void reload();
    void filter();
    void showDevice();
    [[nodiscard]] QString selectedId() const;

    AppModel& m_model;
    QLineEdit* m_search;
    QLabel* m_summary;
    QTreeWidget* m_tree;
    QTreeWidget* m_details;
    QLabel* m_title;
    QPushButton* m_tool;
    QPushButton* m_copy;
    QPushButton* m_save;
    QString m_report; ///< Plain text of the details, for the clipboard.
    QByteArray m_json;
};

/// Page of the interface that tests a kind of device, or an empty text.
[[nodiscard]] QString pageFor(DeviceKind kind);

} // namespace usk

/// @file SecurityPage.h
#pragma once

#include "gui/AppModel.h"

#include <QWidget>

class QLabel;
class QTreeWidget;
class QVBoxLayout;

namespace usk {

/// Problems, suspicious devices, connections and state of the installation.
class SecurityPage final : public QWidget
{
    Q_OBJECT

public:
    explicit SecurityPage(AppModel& model, QWidget* parent = nullptr);

signals:
    void deviceRequested(const QString& id);

private:
    void reload();
    void showDependencies();
    void createReport();

    AppModel& m_model;
    QLabel* m_summary;
    QTreeWidget* m_findings;
    QTreeWidget* m_events;
    QTreeWidget* m_dependencies;
};

} // namespace usk

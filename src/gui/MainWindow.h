/// @file MainWindow.h
#pragma once

#include "gui/AppModel.h"

#include <QMainWindow>

class QLabel;
class QListWidget;
class QStackedWidget;
class QToolButton;

namespace usk {

/// Navigation and pages.
class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(AppModel& model, QWidget* parent = nullptr);

    /// Shows a page, such as "devices" or "storage".
    void showPage(const QString& id);
    [[nodiscard]] QString currentPage() const;
    [[nodiscard]] const QStringList& pageIds() const { return m_ids; }
    [[nodiscard]] QWidget* page(const QString& id) const;
    void present();

signals:
    void themeChanged();
    void languageChanged();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    [[nodiscard]] QWidget* createSidebar();
    void addPage(const QString& id, const QString& title, QWidget* page);
    void showMessage(const QString& text);

    QStringList m_ids;
    QStringList m_titles;
    QWidget* m_sidebar{nullptr};
    QLabel* m_brand{nullptr};
    QListWidget* m_navigation{nullptr};
    QToolButton* m_about{nullptr};
    QStackedWidget* m_stack{nullptr};
    QLabel* m_message{nullptr};
};

} // namespace usk

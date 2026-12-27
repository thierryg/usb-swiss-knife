/// @file ForensicsPage.h
#pragma once

#include "core/forensics/ForensicEngine.h"
#include "gui/AppModel.h"
#include "gui/Async.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QTabWidget;
class QTreeWidget;

namespace usk {

class EntropyView;
class DriveSelector;

/// Search and recovery of data. Everything is read-only, and works on an image of the drive.
class ForensicsPage final : public QWidget
{
    Q_OBJECT

public:
    explicit ForensicsPage(AppModel& model, QWidget* parent = nullptr);
    ~ForensicsPage() override;

    void setSource(const QString& path);

private:
    [[nodiscard]] QWidget* createVolumesTab();
    [[nodiscard]] QWidget* createCarvingTab();
    [[nodiscard]] QWidget* createDeletedTab();
    [[nodiscard]] QWidget* createSearchTab();
    [[nodiscard]] QWidget* createStructureTab();
    [[nodiscard]] QWidget* createMapTab();

    /// Opens the source, runs `work(source, monitor)` in the background, then `done(result)`.
    template <typename Work, typename Done> void analyze(Work work, Done done);
    void setBusy(bool busy);
    void setStatus(const QString& text);
    void acquire();
    void carve();
    void listDeleted();
    void recoverDeleted();
    void search();
    void showStructure();
    void showBytes(quint64 offset);
    void showMap();

    AppModel& m_model;
    CancelFlag m_cancel{createCancelFlag()};
    QList<FoundVolume> m_volumes;
    QList<DeletedFile> m_deleted;
    QLineEdit* m_source;
    QTabWidget* m_tabs;
    QProgressBar* m_progress;
    QPushButton* m_stop;
    QLabel* m_status;
    QTreeWidget* m_volumeList;
    QTreeWidget* m_carved;
    QLineEdit* m_types;
    QTreeWidget* m_deletedList;
    QPushButton* m_recover;
    QLineEdit* m_pattern;
    QTreeWidget* m_matches;
    QTreeWidget* m_fields;
    QPlainTextEdit* m_bytes;
    EntropyView* m_entropy;
    QLabel* m_mapText;
};

} // namespace usk

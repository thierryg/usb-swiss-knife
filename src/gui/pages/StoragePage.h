/// @file StoragePage.h
#pragma once

#include "core/storage/StorageRequest.h"
#include "gui/AppModel.h"
#include "gui/widgets/Widgets.h"

#include <optional>

class QTreeWidget;

namespace usk {

class DriveMap;

/// List of the drives that follows the model.
class DriveSelector final : public CalmComboBox
{
    Q_OBJECT

public:
    explicit DriveSelector(AppModel& model, QWidget* parent = nullptr);
    [[nodiscard]] std::optional<Drive> drive() const;

signals:
    void driveChanged();

private:
    void reload();
    AppModel& m_model;
};

/// Volumes of a drive: mounting, partitions, formatting, encryption, erasure.
class StoragePage final : public ScrollPage
{
    Q_OBJECT

public:
    explicit StoragePage(AppModel& model, QWidget* parent = nullptr);

private:
    [[nodiscard]] QWidget* createVolumes();
    [[nodiscard]] QWidget* createActions();
    void showDrive();
    void updateActions();
    [[nodiscard]] std::optional<Volume> volume() const;
    void execute(const StorageOperation& operation);
    void mountOrUnmount();
    void openVolume();
    void unlockOrLock();
    void editPassphrases();
    void acquire();
    void eject();
    void launch(const QString& program);

    AppModel& m_model;
    DriveSelector* m_drives;
    QLabel* m_summary;
    DriveMap* m_map;
    QTreeWidget* m_volumes;
    QWidget* m_content;
    QPushButton* m_mount;
    QPushButton* m_open;
    QPushButton* m_unlock;
    QPushButton* m_format;
    QPushButton* m_delete;
    QPushButton* m_add;
    QPushButton* m_passphrases;
    QPushButton* m_wipe;
};

} // namespace usk

/// @file BootPage.h
#pragma once

#include "core/storage/ImageInspector.h"
#include "gui/AppModel.h"
#include "gui/widgets/Widgets.h"

#include <optional>

class QCheckBox;
class QLineEdit;
class QRadioButton;
class QSpinBox;

namespace usk {

class DriveSelector;
class EncryptionEditor;

/// Bootable drive: byte copy of an image, or live system with a persistent partition.
class BootPage final : public ScrollPage
{
    Q_OBJECT

public:
    explicit BootPage(AppModel& model, QWidget* parent = nullptr);

    void setImage(const QString& path);

private:
    void showImage(const Result<ImageInfo>& info);
    void updateOptions();
    void create();

    AppModel& m_model;
    std::optional<ImageInfo> m_image;
    QLineEdit* m_path;
    QLabel* m_information;
    QRadioButton* m_copy;
    QRadioButton* m_live;
    QLineEdit* m_checksum;
    QCheckBox* m_verify;
    QWidget* m_liveOptions;
    QLineEdit* m_label;
    QCheckBox* m_bios;
    QCheckBox* m_persistence;
    QSpinBox* m_persistenceSize;
    EncryptionEditor* m_encryption;
    QCheckBox* m_data;
    DriveSelector* m_drives;
    QPushButton* m_create;
};

} // namespace usk

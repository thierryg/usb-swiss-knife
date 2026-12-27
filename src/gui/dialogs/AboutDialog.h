/// @file AboutDialog.h
#pragma once

#include <QDialog>

namespace usk {

/// Version, address of the source code and complete text of the license.
class AboutDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit AboutDialog(QWidget* parent = nullptr);
};

} // namespace usk

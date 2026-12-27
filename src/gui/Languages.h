/// @file Languages.h
/// Languages of the interface.
#pragma once

#include <QList>
#include <QString>

namespace usk {

struct Language
{
    QString code; ///< Such as "fr" or "zh_TW".
    QString name; ///< In the language itself.
};

/// Loads the translations, which are compiled into the program.
class Languages
{
public:
    /// English first, because it is the default.
    [[nodiscard]] static const QList<Language>& all();
    /// Replaces the language of the application. An unknown code gives English.
    /// The windows must then be created again.
    static void apply(const QString& code);
    [[nodiscard]] static QString current();
};

} // namespace usk

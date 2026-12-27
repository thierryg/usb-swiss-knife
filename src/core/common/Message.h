/// @file Message.h
/// Text that can cross a process boundary and still be shown in the language of the user.
#pragma once

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <utility>

/// Marks a message of the core for extraction by lupdate. Every such text belongs to the
/// translation context "Core".
#define USK_TEXT(text) QT_TRANSLATE_NOOP("Core", text)

namespace usk {

/// An English template with its arguments (%1, %2...).
///
/// The privileged helper runs as root without any knowledge of the session. It therefore sends
/// the template and the arguments, and the interface translates them. `localized()` returns the
/// English text when no translator is installed, which is what the helper and the logs need.
struct Message
{
    QString source;
    QStringList arguments{};

    Message() = default;
    Message(const char* text, QStringList values = {}) : source(QString::fromUtf8(text)), arguments(std::move(values))
    {
    }
    Message(QString text, QStringList values = {}) : source(std::move(text)), arguments(std::move(values)) {}

    [[nodiscard]] bool isEmpty() const { return source.isEmpty(); }

    /// The text in the current language.
    [[nodiscard]] QString localized() const
    {
        return source.isEmpty() ? QString() : expand(QCoreApplication::translate("Core", source.toUtf8().constData()));
    }

    /// The original text, for logs and machine-readable output.
    [[nodiscard]] QString english() const { return expand(source); }

    [[nodiscard]] QJsonObject toJson() const
    {
        return {{"text", source}, {"arguments", QJsonArray::fromStringList(arguments)}};
    }

    [[nodiscard]] static Message fromJson(const QJsonObject& object)
    {
        QStringList values;
        for (const auto& value : object["arguments"].toArray()) {
            values << value.toString();
        }
        return {object["text"].toString(), values};
    }

    bool operator==(const Message&) const = default;

private:
    /// Replaces the markers in one pass, so an argument that contains "%1" stays intact.
    [[nodiscard]] QString expand(const QString& text) const
    {
        QString result;
        result.reserve(text.size());
        for (qsizetype i = 0; i < text.size(); ++i) {
            const int digit = text[i] == u'%' && i + 1 < text.size() ? text[i + 1].digitValue() : -1;
            if (digit >= 1 && digit <= arguments.size()) {
                result += arguments[digit - 1];
                ++i;
            } else {
                result += text[i];
            }
        }
        return result;
    }
};

} // namespace usk

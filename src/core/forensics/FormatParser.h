/// @file FormatParser.h
/// Field-by-field decoding of binary formats, inspired by Hachoir.
#pragma once

#include "core/forensics/ByteSource.h"

#include <QJsonObject>
#include <QList>

#include <memory>
#include <optional>
#include <vector>

namespace usk {

/// A field of a file with its position, its value and its sub-fields (Composite).
struct Field
{
    QString name;
    QString value{};
    quint64 offset{0};
    quint64 size{0};
    QList<Field> children{};

    Field& add(QString fieldName, QString fieldValue, quint64 fieldOffset, quint64 fieldSize)
    {
        children.append(Field{std::move(fieldName), std::move(fieldValue), fieldOffset, fieldSize});
        return children.last();
    }
    /// First descendant with this name, or nullptr.
    [[nodiscard]] const Field* find(const QString& wanted) const;
    [[nodiscard]] QJsonObject toJson() const;
};

/// Result of a parser.
struct ParsedFile
{
    QString format;      ///< "JPEG image"
    QString extension;   ///< "jpg"
    quint64 size{0};     ///< Size computed from the structure, not from a file system.
    bool complete{true}; ///< False when the end was not found and the size is an estimate.
    Field root{};
};

/// Decodes one format (Strategy). A parser never trusts a length: each one is compared with the
/// limit, and each loop has a maximum number of iterations.
class IFormatParser
{
public:
    virtual ~IFormatParser() = default;
    /// Constant bytes of the format and their position. The carver searches for them first.
    [[nodiscard]] virtual QByteArray magic() const = 0;
    [[nodiscard]] virtual int magicOffset() const { return 0; }
    /// Returns nothing when the structure is not valid.
    /// @param limit the file cannot continue after this offset.
    [[nodiscard]] virtual std::optional<ParsedFile> parse(const IByteSource& source, quint64 offset,
                                                          quint64 limit) const = 0;
};

/// Every known parser.
class FormatRegistry
{
public:
    [[nodiscard]] static const FormatRegistry& instance();
    [[nodiscard]] const std::vector<std::unique_ptr<IFormatParser>>& parsers() const { return m_parsers; }
    /// Identifies and decodes the data at an offset.
    [[nodiscard]] std::optional<ParsedFile> parse(const IByteSource& source, quint64 offset = 0) const;
    /// Extensions that the carver can recover.
    [[nodiscard]] QStringList extensions() const;

private:
    FormatRegistry();
    std::vector<std::unique_ptr<IFormatParser>> m_parsers;
};

/// Hexadecimal and text view of the bytes around an offset.
[[nodiscard]] QString hexDump(const IByteSource& source, quint64 offset, int length);

} // namespace usk

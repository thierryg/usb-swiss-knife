#include "core/storage/BootConfigPatcher.h"

#include <QRegularExpression>

namespace usk {

bool BootConfigPatcher::isBootConfig(const QString& relativePath)
{
    const auto name = relativePath.section(u'/', -1).toLower();
    return name.endsWith(".cfg") || (name.endsWith(".conf") && relativePath.contains("loader/"));
}

QByteArray BootConfigPatcher::patch(const QByteArray& text) const
{
    QByteArray result;
    result.reserve(text.size() + 256);
    qsizetype start = 0;
    while (start < text.size()) {
        auto end = text.indexOf('\n', start);
        end = end < 0 ? text.size() : end;
        result += patchLine(text.mid(start, end - start));
        if (end < text.size()) {
            result += '\n';
        }
        start = end + 1;
    }
    return result;
}

QByteArray BootConfigPatcher::patchLine(QByteArray line) const
{
    // Fedora, Arch and others search for the volume by its label, which is now different.
    if (!m_options.oldLabel.isEmpty() && m_options.oldLabel != m_options.newLabel) {
        const auto old = m_options.oldLabel.toUtf8();
        auto escaped = old;
        escaped.replace(' ', "\\x20");
        for (const auto& key :
             {QByteArray("CDLABEL="), QByteArray("LABEL="), QByteArray("archisolabel="), QByteArray("-l '")}) {
            for (const auto& label : {escaped, old}) {
                line.replace(key + label, key + m_options.newLabel.toUtf8());
            }
        }
    }
    if (!m_options.persistence) {
        return line;
    }

    static const QRegularExpression kernelLine(R"(^\s*(linux|linuxefi|append|kernel|options)\s)",
                                               QRegularExpression::CaseInsensitiveOption);
    if (!kernelLine.match(QString::fromUtf8(line)).hasMatch()) {
        return line;
    }
    QByteArray parameters;
    if (line.contains("boot=live")) {
        parameters = m_options.encryptedPersistence ? "persistence persistence-encryption=luks" : "persistence";
    } else if (line.contains("boot=casper") || line.contains("/casper/")) {
        parameters = "persistent";
    }
    static const QRegularExpression present(R"(\s(persistence|persistent)(\s|$))");
    if (parameters.isEmpty() || present.match(QString::fromUtf8(line)).hasMatch()) {
        return line;
    }
    // The parameters after "---" are for the installed system, not for the live system.
    const auto separator = line.indexOf(" ---");
    const bool carriageReturn = line.endsWith('\r');
    if (separator >= 0) {
        return line.insert(separator, ' ' + parameters);
    }
    if (carriageReturn) {
        line.chop(1);
    }
    while (line.endsWith(' ')) {
        line.chop(1);
    }
    return line + ' ' + parameters + (carriageReturn ? "\r" : "");
}

} // namespace usk

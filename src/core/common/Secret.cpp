#include "core/common/Secret.h"

#include <QRandomGenerator>
#include <QSet>

#include <algorithm>
#include <cmath>

#include <string.h>

namespace usk {

void wipeBytes(QByteArray& bytes) noexcept
{
    if (!bytes.isEmpty()) {
        ::explicit_bzero(bytes.data(), static_cast<size_t>(bytes.size()));
        bytes.clear();
    }
}

void Secret::wipe() noexcept
{
    wipeBytes(m_bytes);
}

PassphraseStrength estimateStrength(const QString& passphrase)
{
    if (passphrase.isEmpty()) {
        return {};
    }
    double alphabet = 0;
    const auto has = [&passphrase](auto predicate) { return std::ranges::any_of(passphrase, predicate); };
    alphabet += has([](QChar c) { return c.isLower(); }) ? 26 : 0;
    alphabet += has([](QChar c) { return c.isUpper(); }) ? 26 : 0;
    alphabet += has([](QChar c) { return c.isDigit(); }) ? 10 : 0;
    alphabet += has([](QChar c) { return !c.isLetterOrNumber(); }) ? 32 : 0;
    alphabet = std::max(alphabet, 26.0);

    // A character that repeats or continues a sequence (aaa, 123, cba) adds almost nothing.
    double effective = 1;
    for (qsizetype i = 1; i < passphrase.size(); ++i) {
        const int step = passphrase[i].unicode() - passphrase[i - 1].unicode();
        effective += std::abs(step) <= 1 ? 0.2 : 1.0;
    }
    const auto distinct = static_cast<double>(QSet<QChar>(passphrase.cbegin(), passphrase.cend()).size());
    effective = std::min(effective, distinct * 2);

    PassphraseStrength result;
    result.bits = effective * std::log2(alphabet);
    result.score = result.bits < 30 ? 0 : result.bits < 45 ? 1 : result.bits < 60 ? 2 : result.bits < 80 ? 3 : 4;
    return result;
}

QString generateRecoveryKey()
{
    static const QString alphabet = QStringLiteral("ABCDEFGHJKMNPQRSTUVWXYZ23456789");
    QString key;
    for (int i = 0; i < 40; ++i) {
        if (i > 0 && i % 5 == 0) {
            key += u'-';
        }
        key += alphabet[QRandomGenerator::system()->bounded(static_cast<int>(alphabet.size()))];
    }
    return key;
}

} // namespace usk

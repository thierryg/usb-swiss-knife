/// @file Secret.h
/// Storage for passphrases.
#pragma once

#include <QByteArray>
#include <QString>

namespace usk {

/// Holds a passphrase and overwrites its memory when it is destroyed.
///
/// The class has no conversion to QString and no stream operator, so a passphrase cannot end in
/// a log by accident. Secrets travel through pipes only: never in an argument list, which every
/// user can read in /proc, and never in an environment variable.
class Secret
{
public:
    Secret() = default;
    explicit Secret(const QString& text) : Secret(text.toUtf8()) {}
    explicit Secret(const QByteArray& bytes) : m_bytes(bytes.constData(), bytes.size()) {}
    Secret(const Secret& other) : Secret(other.m_bytes) {}
    Secret(Secret&& other) noexcept : m_bytes(std::move(other.m_bytes)) { other.wipe(); }
    Secret& operator=(Secret other) noexcept
    {
        m_bytes.swap(other.m_bytes);
        return *this;
    }
    ~Secret() { wipe(); }

    [[nodiscard]] bool isEmpty() const { return m_bytes.isEmpty(); }
    [[nodiscard]] qsizetype size() const { return m_bytes.size(); }
    /// The raw bytes. Callers write them to a pipe and keep no copy.
    [[nodiscard]] const QByteArray& reveal() const { return m_bytes; }
    bool operator==(const Secret& other) const { return m_bytes == other.m_bytes; }

private:
    void wipe() noexcept;

    QByteArray m_bytes; ///< Never shared: every copy is deep, so wiping is effective.
};

/// Overwrites a buffer with zeros in a way that the compiler cannot remove.
void wipeBytes(QByteArray& bytes) noexcept;

/// Strength of a passphrase, for the meter of the interface.
struct PassphraseStrength
{
    double bits{0}; ///< Rough upper bound of the entropy.
    int score{0};   ///< 0 (refused) to 4 (very strong).
};
[[nodiscard]] PassphraseStrength estimateStrength(const QString& passphrase);

/// Random recovery key: eight groups of five characters, without look-alike characters
/// (about 194 bits).
[[nodiscard]] QString generateRecoveryKey();

} // namespace usk

/// @file VeraCryptFormat.h
/// Creation of VeraCrypt volumes.
#pragma once

#include "core/common/Secret.h"
#include "core/storage/BlockIo.h"

namespace usk {

/// Fields of a volume header, before its encryption.
struct VeraCryptHeader
{
    quint64 volumeSize{0}; ///< Size of the encrypted area.
    quint32 sectorSize{512};
    QByteArray masterKey{}; ///< Two keys of 32 bytes for AES-256-XTS.
};

/// Encrypts a header: PBKDF2-HMAC-SHA-512 with 500 000 iterations, then AES-256-XTS.
/// @param salt 64 random bytes.
/// @return 512 bytes.
[[nodiscard]] Result<QByteArray> encodeVeraCryptHeader(const VeraCryptHeader& header, const Secret& passphrase,
                                                       const QByteArray& salt);

/// Decrypts and verifies a header. Used by the tests and after the creation of a volume.
[[nodiscard]] Result<VeraCryptHeader> decodeVeraCryptHeader(const QByteArray& data, const Secret& passphrase);

/// Writes the main header and its copy at the end of the volume.
///
/// The packages of VeraCrypt are absent from most distributions, and cryptsetup opens its volumes
/// but does not create them. The format is public and stable, so it is implemented here. The
/// areas reserved for a hidden volume contain random data, as the specification requires.
[[nodiscard]] Status createVeraCryptVolume(BlockTarget& target, const Secret& passphrase);

} // namespace usk

#include "core/storage/VeraCryptFormat.h"

#include "core/common/Units.h"

#include <QtEndian>

#include <cstring>
#include <memory>

#include <openssl/evp.h>
#include <openssl/rand.h>

namespace usk {
namespace {

// https://veracrypt.fr/en/VeraCrypt%20Volume%20Format%20Specification.html
constexpr int HEADER_SIZE = 512;
constexpr int SALT_SIZE = 64;
constexpr int KEY_SIZE = 64;
constexpr int ITERATIONS = 500'000;
constexpr quint64 AREA = 64 * KiB;        ///< Header with its padding.
constexpr quint64 DATA_OFFSET = 2 * AREA; ///< Main header, then header of a hidden volume.
constexpr quint16 FORMAT_VERSION = 5;
constexpr quint16 MINIMUM_PROGRAM = 0x010b;

quint32 crc32(const char* data, int size)
{
    quint32 crc = 0xffffffff;
    for (int i = 0; i < size; ++i) {
        crc ^= static_cast<quint8>(data[i]);
        for (int bit = 0; bit < 8; ++bit) {
            crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
        }
    }
    return ~crc;
}

template <typename T> void put(QByteArray& data, int offset, T value)
{
    qToBigEndian(value, data.data() + offset);
}
template <typename T> T get(const QByteArray& data, int offset)
{
    return qFromBigEndian<T>(data.constData() + offset);
}

QByteArray randomBytes(int size)
{
    QByteArray bytes(size, '\0');
    if (::RAND_bytes(reinterpret_cast<uchar*>(bytes.data()), size) != 1) {
        bytes.clear();
    }
    return bytes;
}

/// Encrypts or decrypts the part of the header that follows the salt.
bool transform(QByteArray& header, const Secret& passphrase, const QByteArray& salt, bool encrypt)
{
    QByteArray key(KEY_SIZE, '\0');
    auto* keyData = reinterpret_cast<uchar*>(key.data());
    const std::unique_ptr<EVP_CIPHER_CTX, decltype(&::EVP_CIPHER_CTX_free)> context(::EVP_CIPHER_CTX_new(),
                                                                                    ::EVP_CIPHER_CTX_free);
    const uchar unit[16]{}; // The header is the data unit 0.
    auto* data = reinterpret_cast<uchar*>(header.data()) + SALT_SIZE;
    int length = 0;
    const bool done = ::PKCS5_PBKDF2_HMAC(passphrase.reveal().constData(), static_cast<int>(passphrase.size()),
                                          reinterpret_cast<const uchar*>(salt.constData()), SALT_SIZE, ITERATIONS,
                                          ::EVP_sha512(), KEY_SIZE, keyData) == 1 &&
                      ::EVP_CipherInit_ex(context.get(), ::EVP_aes_256_xts(), nullptr, keyData, unit, encrypt) == 1 &&
                      ::EVP_CipherUpdate(context.get(), data, &length, data, HEADER_SIZE - SALT_SIZE) == 1;
    wipeBytes(key);
    return done;
}

} // namespace

Result<QByteArray> encodeVeraCryptHeader(const VeraCryptHeader& header, const Secret& passphrase,
                                         const QByteArray& salt)
{
    const auto failure = [] { return fail(ErrorCode::Process, USK_TEXT("The encryption of the volume failed.")); };
    if (header.masterKey.size() != KEY_SIZE || salt.size() != SALT_SIZE) {
        return failure();
    }
    QByteArray data(HEADER_SIZE, '\0');
    std::memcpy(data.data(), salt.constData(), SALT_SIZE);
    std::memcpy(data.data() + 64, "VERA", 4);
    put(data, 68, FORMAT_VERSION);
    put(data, 70, MINIMUM_PROGRAM);
    put(data, 100, header.volumeSize);
    put(data, 108, DATA_OFFSET);
    put(data, 116, header.volumeSize);
    put(data, 128, header.sectorSize);
    std::memcpy(data.data() + 256, header.masterKey.constData(), KEY_SIZE);
    put(data, 72, crc32(data.constData() + 256, 256));
    put(data, 252, crc32(data.constData() + 64, 188));
    if (!transform(data, passphrase, salt, true)) {
        wipeBytes(data);
        return failure();
    }
    return data;
}

Result<VeraCryptHeader> decodeVeraCryptHeader(const QByteArray& data, const Secret& passphrase)
{
    auto header = data.left(HEADER_SIZE);
    if (header.size() != HEADER_SIZE || !transform(header, passphrase, data.left(SALT_SIZE), false) ||
        header.mid(64, 4) != "VERA" || get<quint32>(header, 72) != crc32(header.constData() + 256, 256) ||
        get<quint32>(header, 252) != crc32(header.constData() + 64, 188)) {
        return fail(ErrorCode::Denied, USK_TEXT("The passphrase is wrong, or this is not a VeraCrypt volume."));
    }
    VeraCryptHeader result{get<quint64>(header, 100), get<quint32>(header, 128), header.mid(256, KEY_SIZE)};
    wipeBytes(header);
    return result;
}

Status createVeraCryptVolume(BlockTarget& target, const Secret& passphrase)
{
    const quint64 size = target.size();
    if (size < 4 * DATA_OFFSET || size % 512 != 0) {
        return fail(ErrorCode::InvalidArgument,
                    {USK_TEXT("%1 needs at least %2."), {"VeraCrypt", formatSize(4 * DATA_OFFSET)}});
    }
    VeraCryptHeader header{size - 2 * DATA_OFFSET, 512, randomBytes(KEY_SIZE)};
    // XTS forbids two identical halves. The probability is negligible, but the check is free.
    if (header.masterKey.left(KEY_SIZE / 2) == header.masterKey.right(KEY_SIZE / 2)) {
        return fail(ErrorCode::Process, USK_TEXT("The encryption of the volume failed."));
    }
    AlignedBuffer buffer(static_cast<qint64>(DATA_OFFSET));
    const auto writeArea = [&](quint64 offset) -> Status {
        const auto filling = randomBytes(static_cast<int>(DATA_OFFSET));
        const auto encoded = encodeVeraCryptHeader(header, passphrase, randomBytes(SALT_SIZE)); // A salt per copy.
        if (filling.isEmpty() || !encoded) {
            return fail(ErrorCode::Process, USK_TEXT("The encryption of the volume failed."));
        }
        std::memcpy(buffer.data(), filling.constData(), DATA_OFFSET);
        std::memcpy(buffer.data(), encoded->constData(), HEADER_SIZE);
        return target.write(buffer.data(), buffer.size(), offset);
    };
    auto status = writeArea(0);
    if (status) {
        status = writeArea(target.size() - DATA_OFFSET);
    }
    wipeBytes(header.masterKey);
    USK_TRY(status);
    return target.flush();
}

} // namespace usk

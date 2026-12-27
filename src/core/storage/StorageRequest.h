/// @file StorageRequest.h
/// Operations that the privileged helper accepts.
#pragma once

#include "core/common/Result.h"
#include "core/common/Secret.h"
#include "core/storage/BlockTypes.h"
#include "core/storage/FilesystemCatalog.h"

#include <variant>

namespace usk {

/// Encryption of a partition.
struct EncryptionOptions
{
    /// BitLocker volumes can be opened, but no program for Linux creates them.
    enum class Kind { None, Luks2, Luks1, VeraCrypt, BitLocker };

    Kind kind{Kind::None};
    QString cipher{"aes-xts-plain64"};
    int keyBits{512};
    QString derivation{"argon2id"}; ///< Key derivation of LUKS2. LUKS1 only supports PBKDF2.
    int iterationMs{2000};
    Secret passphrase{};
    Secret recoveryKey{}; ///< Optional second passphrase.

    [[nodiscard]] bool isEnabled() const { return kind != Kind::None; }
};

/// A partition to create.
struct PartitionSpec
{
    quint64 size{0};             ///< Zero: the rest of the drive.
    QString filesystem{"exfat"}; ///< Identifier in the catalog, or "none".
    QString label{};
    OptionValues options{};
    bool bootable{false};
    EncryptionOptions encryption{};
};

enum class PartitionTable { Gpt, Mbr, None };
enum class EraseMethod { Quick, Zero, Random, Discard };

/// Erases the drive and creates new partitions. One partition is a complete format.
struct LayoutRequest
{
    PartitionTable table{PartitionTable::Gpt};
    EraseMethod erase{EraseMethod::Quick};
    QList<PartitionSpec> partitions{};
};

/// Formats one partition and keeps the others.
struct FormatPartitionRequest
{
    int number{0};
    PartitionSpec specification{};
};

/// Adds a partition in the free space.
struct AddPartitionRequest
{
    PartitionSpec specification{};
};

struct DeletePartitionRequest
{
    int number{0};
};

/// Sequences of passes that make the recovery of the data impossible or impractical.
enum class EraseProfile {
    Clear,   ///< One pass of zeros: the "Clear" level of NIST SP 800-88.
    Random,  ///< One pass of random data.
    Dod,     ///< Zeros, ones, random data: DoD 5220.22-M.
    Vsitr,   ///< Seven alternating passes: German VSITR.
    Maximum, ///< Two random passes, to reach the spare blocks of the flash memory, then zeros.
};

/// One pass over the whole drive.
struct ErasePass
{
    bool random{false};
    quint8 pattern{0};
};
[[nodiscard]] QList<ErasePass> passesOf(EraseProfile profile);

/// Destroys the whole content of the drive.
struct EraseRequest
{
    EraseProfile profile{EraseProfile::Clear};
    bool verify{true};    ///< Reads the drive after the last pass and compares every byte.
    bool hardware{false}; ///< First asks the drive to erase itself, including its spare blocks.
};

/// Overwrites the free space of a partition: the deleted files cannot be recovered, and the
/// existing files are kept.
struct WipeFreeSpaceRequest
{
    int number{0}; ///< Zero: a drive without a partition table.
};

/// Opens an encrypted partition that UDisks2 does not recognize.
struct UnlockRequest
{
    int number{0};
    EncryptionOptions::Kind kind{EncryptionOptions::Kind::VeraCrypt};
    Secret passphrase{};
};

/// Copies an image byte by byte, like balenaEtcher.
struct WriteImageRequest
{
    QString image;
    QString sha256{}; ///< Expected checksum of the image file. Optional.
    bool verify{true};
};

/// Copies the files of an ISO on a FAT32 partition, like UNetbootin, with an optional
/// persistent partition and an optional partition for files.
struct LiveUsbRequest
{
    QString image;
    QString sha256{};
    QString label{"LIVE"};
    bool legacyBoot{true};                     ///< Also installs GRUB for BIOS computers.
    quint64 persistenceSize{0};                ///< Zero: no persistence.
    QString persistenceLabel{"persistence"};   ///< Name that the live system searches for.
    EncryptionOptions persistenceEncryption{}; ///< Debian Live and Kali only.
    bool dataPartition{false};                 ///< exFAT partition in the remaining space.
};

/// Copies the drive in a file.
struct AcquireRequest
{
    QString output;
};

/// Detects the drives that announce a false capacity. Destroys the data.
struct CapacityTestRequest
{
    bool complete{false}; ///< Tests every block instead of a sample.
};

/// Measures the reading speed. Reads only.
struct BenchmarkRequest
{
};

/// Manages the passphrases of an encrypted partition.
struct LuksKeyRequest
{
    enum class Action { Add, Change, Remove };
    int number{0}; ///< Zero: the whole drive is encrypted.
    Action action{Action::Add};
    Secret passphrase{};
    Secret newPassphrase{};
};

using StorageOperation =
    std::variant<LayoutRequest, FormatPartitionRequest, AddPartitionRequest, DeletePartitionRequest, EraseRequest,
                 WriteImageRequest, LiveUsbRequest, AcquireRequest, CapacityTestRequest, BenchmarkRequest,
                 LuksKeyRequest, WipeFreeSpaceRequest, UnlockRequest>;

/// A drive and what to do with it.
struct StorageRequest
{
    DeviceIdentity device;
    StorageOperation operation;

    /// True when data can be lost.
    [[nodiscard]] bool isDestructive() const;
    /// Verifies every value that does not depend on the drive.
    [[nodiscard]] Status validate() const;

    [[nodiscard]] QJsonObject toJson() const;
    [[nodiscard]] static Result<StorageRequest> fromJson(const QJsonObject& object);
};

/// Helper for std::visit.
template <typename... Functions> struct Overloaded : Functions...
{
    using Functions::operator()...;
};
template <typename... Functions> Overloaded(Functions...) -> Overloaded<Functions...>;

} // namespace usk

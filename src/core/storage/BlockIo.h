/// @file BlockIo.h
/// Fast access to a whole drive: copy, verification, erasure and measurements.
///
/// Every function works on a block device or on a regular file, so the tests use files.
#pragma once

#include "core/common/FileSystem.h"
#include "core/common/Result.h"
#include "core/storage/ImageSource.h"
#include "core/storage/StorageRequest.h"

#include <functional>
#include <memory>

namespace usk {

/// Progress of an operation, and the way to stop it.
struct IoMonitor
{
    /// Fraction from 0 to 1 and speed in bytes per second.
    std::function<void(double fraction, double bytesPerSecond)> progress{};
    std::function<bool()> cancelled{};
};

/// Memory aligned for direct input and output.
class AlignedBuffer
{
public:
    static constexpr qint64 ALIGNMENT = 4096;

    explicit AlignedBuffer(qint64 size);

    [[nodiscard]] char* data() const { return m_data.get(); }
    [[nodiscard]] qint64 size() const { return m_size; }

private:
    struct Free
    {
        void operator()(char* pointer) const { std::free(pointer); }
    };
    std::unique_ptr<char, Free> m_data;
    qint64 m_size;
};

/// A drive or a file, opened without the cache of the kernel when it is possible. The speeds are
/// then real, and a verification reads the drive and not the memory.
class BlockTarget
{
public:
    enum class Mode { Read, ReadWrite };

    [[nodiscard]] static Result<BlockTarget> open(const QString& path, Mode mode);

    [[nodiscard]] quint64 size() const { return m_size; }
    [[nodiscard]] int descriptor() const { return m_file.get(); }
    /// The offset, the size and the address must be multiples of AlignedBuffer::ALIGNMENT, except
    /// for the end of a drive.
    [[nodiscard]] Status write(const char* data, qint64 size, quint64 offset);
    /// Returns the number of bytes read, smaller than `size` at the end only.
    [[nodiscard]] Result<qint64> read(char* data, qint64 size, quint64 offset) const;
    /// Writes the caches of the kernel and of the drive, then empties the former.
    [[nodiscard]] Status flush();

private:
    FileDescriptor m_file;
    quint64 m_size{0};
};

/// Outcome of a copy.
struct CopyResult
{
    quint64 bytes{0};
    QString sha256{};
    QString sha512{}; ///< Computed for an acquisition only.
    double bytesPerSecond{0};
};

/// Copies an image. The first block is written at the end: an interrupted copy does not look
/// like a valid drive, and the desktop does not mount it in the meantime.
[[nodiscard]] Result<CopyResult> writeImage(ImageSource& source, BlockTarget& target, bool verify,
                                            const IoMonitor& monitor);

/// Overwrites the target. The random data is a stream of AES-256 in counter mode with a key
/// that is forgotten afterwards: it is as fast as the drive, and the verification can compute it
/// again.
/// @param verify also reads everything back and compares every byte.
[[nodiscard]] Status fillTarget(BlockTarget& target, const ErasePass& pass, bool verify, const IoMonitor& monitor);

/// Fills the free space of a mounted volume with random data, then releases it. Returns the
/// number of bytes written.
[[nodiscard]] Result<quint64> wipeFreeSpace(const QString& directory, const IoMonitor& monitor);

/// Copies the whole target to an open file and computes its checksums.
[[nodiscard]] Result<CopyResult> acquire(const BlockTarget& source, int output, const IoMonitor& monitor);

/// SHA-256 of a regular file.
[[nodiscard]] Result<QString> hashFile(int descriptor, const IoMonitor& monitor);

struct CapacityResult
{
    quint64 announced{0};
    quint64 verified{0}; ///< Bytes from the start that keep their content.
    int badBlocks{0};
    int testedBlocks{0};
    double writeSpeed{0};
    double readSpeed{0};

    [[nodiscard]] bool isGenuine() const { return badBlocks == 0; }
};

/// Writes signed blocks everywhere, then reads them back. A counterfeit drive reuses its memory:
/// the last blocks overwrite the first ones.
[[nodiscard]] Result<CapacityResult> testCapacity(BlockTarget& target, bool complete, const IoMonitor& monitor);

struct BenchmarkResult
{
    double sequentialRead{0}; ///< Bytes per second.
    double randomRead{0};     ///< Operations of 4 KiB per second.
    double averageLatencyMs{0};
    double slowestLatencyMs{0};
};

/// Measures the reading speed. Nothing is written.
[[nodiscard]] Result<BenchmarkResult> benchmark(const BlockTarget& target, const IoMonitor& monitor);

/// First difference between two files.
struct Comparison
{
    bool identical{false};
    quint64 firstDifference{0};
    quint64 differentBlocks{0}; ///< Number of blocks of 4 KiB that differ.
    quint64 leftSize{0};
    quint64 rightSize{0};
};
[[nodiscard]] Result<Comparison> compareFiles(const QString& left, const QString& right, const IoMonitor& monitor);

} // namespace usk

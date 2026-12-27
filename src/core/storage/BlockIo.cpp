#include "core/storage/BlockIo.h"

#include "core/common/Units.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QRandomGenerator>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <new>
#include <vector>

#include <fcntl.h>
#include <linux/fs.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace usk {
namespace {

constexpr qint64 CHUNK = 4 * static_cast<qint64>(MiB);
constexpr qint64 SAMPLE = 1 * static_cast<qint64>(MiB);
constexpr qint64 SMALL = 4096;

/// Computes the speed and limits the number of notifications.
class Meter
{
public:
    Meter(const IoMonitor& monitor, quint64 total) : m_monitor(monitor), m_total(total) { m_clock.start(); }

    /// Returns an error when the user stopped the operation.
    [[nodiscard]] Status advance(quint64 done)
    {
        if (m_monitor.cancelled && m_monitor.cancelled()) {
            return fail(ErrorCode::Cancelled, USK_TEXT("The operation was cancelled."));
        }
        if (m_monitor.progress && (m_last < 0 || m_clock.elapsed() - m_last >= 200 || done >= m_total)) {
            m_last = m_clock.elapsed();
            const double fraction = m_total == 0 ? 0 : static_cast<double>(done) / static_cast<double>(m_total);
            m_monitor.progress(std::min(1.0, fraction), speed(done));
        }
        return {};
    }
    [[nodiscard]] double speed(quint64 bytes) const
    {
        const auto elapsed = static_cast<double>(m_clock.nsecsElapsed()) / 1e9;
        return elapsed > 0 ? static_cast<double>(bytes) / elapsed : 0;
    }

private:
    const IoMonitor& m_monitor;
    quint64 m_total;
    QElapsedTimer m_clock;
    qint64 m_last{-1};
};

/// Progress for one half of an operation that has two phases.
IoMonitor partOf(const IoMonitor& monitor, double start, double share)
{
    return {[&monitor, start, share](double fraction, double speed) {
                if (monitor.progress) {
                    monitor.progress(start + fraction * share, speed);
                }
            },
            monitor.cancelled};
}

qint64 roundUp(qint64 value, qint64 multiple)
{
    return (value + multiple - 1) / multiple * multiple;
}

/// Reproducible stream of the content of one pass.
class PatternStream
{
public:
    explicit PatternStream(const ErasePass& pass) : m_pass(pass)
    {
        if (pass.random) {
            for (size_t done = 0; done < m_key.size();) {
                const auto count = ::getrandom(m_key.data() + done, m_key.size() - done, 0);
                done += static_cast<size_t>(std::max<ssize_t>(count, 0));
            }
            m_context.reset(::EVP_CIPHER_CTX_new());
        }
        rewind();
    }
    ~PatternStream() { ::OPENSSL_cleanse(m_key.data(), m_key.size()); }
    PatternStream(const PatternStream&) = delete;
    PatternStream& operator=(const PatternStream&) = delete;

    void rewind()
    {
        if (m_pass.random) {
            constexpr std::array<uchar, 16> start{};
            ::EVP_EncryptInit_ex(m_context.get(), ::EVP_aes_256_ctr(), nullptr, m_key.data(), start.data());
        }
    }
    void next(AlignedBuffer& buffer)
    {
        std::memset(buffer.data(), m_pass.pattern, static_cast<size_t>(buffer.size()));
        if (m_pass.random) {
            auto* data = reinterpret_cast<uchar*>(buffer.data());
            int length = 0;
            ::EVP_EncryptUpdate(m_context.get(), data, &length, data, static_cast<int>(buffer.size()));
        }
    }

private:
    struct Free
    {
        void operator()(EVP_CIPHER_CTX* context) const { ::EVP_CIPHER_CTX_free(context); }
    };
    ErasePass m_pass;
    std::array<uchar, 32> m_key{};
    std::unique_ptr<EVP_CIPHER_CTX, Free> m_context;
};

/// Unique content for each block, so a block that appears at another place is detected.
void signBlock(char* data, qint64 size, quint64 offset, quint64 seed)
{
    auto* words = reinterpret_cast<quint64*>(data);
    quint64 state = offset ^ seed;
    for (qint64 i = 0; i < size / 8; ++i) {
        // splitmix64: fast, and its output cannot be compressed by the controller of the drive.
        state += 0x9e3779b97f4a7c15ULL;
        quint64 value = state;
        value = (value ^ value >> 30) * 0xbf58476d1ce4e5b9ULL;
        value = (value ^ value >> 27) * 0x94d049bb133111ebULL;
        words[i] = value ^ value >> 31;
    }
}

Status verifyCopy(const BlockTarget& target, const CopyResult& expected, const IoMonitor& monitor)
{
    AlignedBuffer buffer(CHUNK);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    Meter meter(monitor, expected.bytes);
    for (quint64 offset = 0; offset < expected.bytes;) {
        const auto wanted = std::min<qint64>(CHUNK, static_cast<qint64>(expected.bytes - offset));
        const auto count = target.read(buffer.data(), roundUp(wanted, SMALL), offset);
        if (!count) {
            return std::unexpected(count.error());
        }
        if (*count < wanted) {
            return fail(ErrorCode::Integrity, USK_TEXT("The drive ended before the image."));
        }
        hash.addData(buffer.data(), static_cast<int>(wanted));
        offset += static_cast<quint64>(wanted);
        USK_TRY(meter.advance(offset));
    }
    if (hash.result().toHex() != expected.sha256.toLatin1()) {
        return fail(ErrorCode::Integrity,
                    USK_TEXT("The drive does not contain what was written. It may be defective or "
                             "counterfeit."));
    }
    return {};
}

} // namespace

AlignedBuffer::AlignedBuffer(qint64 size) : m_size(size)
{
    void* memory = nullptr;
    if (::posix_memalign(&memory, ALIGNMENT, static_cast<size_t>(size)) != 0) {
        throw std::bad_alloc();
    }
    std::memset(memory, 0, static_cast<size_t>(size));
    m_data.reset(static_cast<char*>(memory));
}

Result<BlockTarget> BlockTarget::open(const QString& path, Mode mode)
{
    const auto name = QFile::encodeName(path);
    const int flags = (mode == Mode::Read ? O_RDONLY : O_RDWR) | O_CLOEXEC;
    BlockTarget target;
    target.m_file = FileDescriptor(::open(name.constData(), flags | O_DIRECT));
    if (!target.m_file.isValid() && errno == EINVAL) { // Not supported by tmpfs, for example.
        target.m_file = FileDescriptor(::open(name.constData(), flags));
    }
    if (!target.m_file.isValid()) {
        return failErrno({USK_TEXT("Cannot open the drive %1."), {path}});
    }
    struct stat info
    {
    };
    ::fstat(target.m_file.get(), &info);
    if (S_ISBLK(info.st_mode)) {
        quint64 size = 0;
        if (::ioctl(target.m_file.get(), BLKGETSIZE64, &size) != 0) {
            return failErrno({USK_TEXT("Cannot open the drive %1."), {path}});
        }
        target.m_size = size;
    } else {
        target.m_size = static_cast<quint64>(info.st_size);
    }
    return target;
}

Status BlockTarget::write(const char* data, qint64 size, quint64 offset)
{
    for (qint64 done = 0; done < size;) {
        const auto count =
            ::pwrite(m_file.get(), data + done, static_cast<size_t>(size - done), static_cast<off_t>(offset) + done);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return failErrno(
                {USK_TEXT("Writing to the drive failed at %1."), {formatSize(offset + static_cast<quint64>(done))}});
        }
        done += count;
    }
    return {};
}

Result<qint64> BlockTarget::read(char* data, qint64 size, quint64 offset) const
{
    qint64 done = 0;
    while (done < size) {
        const auto count =
            ::pread(m_file.get(), data + done, static_cast<size_t>(size - done), static_cast<off_t>(offset) + done);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count < 0) {
            return failErrno(
                {USK_TEXT("Reading the drive failed at %1."), {formatSize(offset + static_cast<quint64>(done))}});
        }
        if (count == 0) {
            break;
        }
        done += count;
        if (count % SMALL != 0) { // The end: another direct read would not be aligned.
            break;
        }
    }
    return done;
}

Status BlockTarget::flush()
{
    if (::fsync(m_file.get()) != 0) {
        return failErrno(USK_TEXT("The drive did not accept all the data."));
    }
    ::ioctl(m_file.get(), BLKFLSBUF, 0); // Fails on a regular file, which is harmless.
    ::posix_fadvise(m_file.get(), 0, 0, POSIX_FADV_DONTNEED);
    return {};
}

Result<CopyResult> writeImage(ImageSource& source, BlockTarget& target, bool verify, const IoMonitor& monitor)
{
    if (!source.isCompressed() && static_cast<quint64>(source.fileSize()) > target.size()) {
        return fail(ErrorCode::InvalidArgument,
                    {USK_TEXT("The image needs %1, and the drive has %2."),
                     {formatSize(static_cast<quint64>(source.fileSize())), formatSize(target.size())}});
    }
    AlignedBuffer first(CHUNK);
    AlignedBuffer buffer(CHUNK);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    CopyResult result;
    qint64 firstSize = 0;
    const auto writing = partOf(monitor, 0, verify ? 0.6 : 1.0);
    // The progress follows the file, because the size of the decompressed data is not known.
    Meter meter(writing, static_cast<quint64>(source.fileSize()));

    for (;;) {
        auto& block = result.bytes == 0 ? first : buffer;
        const auto count = source.read(block.data(), CHUNK);
        if (!count) {
            return std::unexpected(count.error());
        }
        if (*count == 0) {
            break;
        }
        hash.addData(block.data(), static_cast<int>(*count));
        const auto padded = roundUp(*count, SMALL);
        std::memset(block.data() + *count, 0, static_cast<size_t>(padded - *count));
        if (result.bytes + static_cast<quint64>(*count) > target.size()) {
            return fail(ErrorCode::InvalidArgument, {USK_TEXT("The decompressed image is larger than the drive (%1)."),
                                                     {formatSize(target.size())}});
        }
        // The size of a drive is not always a multiple of 4 KiB.
        const auto size = std::min<qint64>(padded, static_cast<qint64>(target.size() - result.bytes));
        if (result.bytes == 0) {
            firstSize = size;
        } else {
            USK_TRY(target.write(block.data(), size, result.bytes));
        }
        result.bytes += static_cast<quint64>(*count);
        USK_TRY(meter.advance(static_cast<quint64>(source.position())));
        if (*count < CHUNK) {
            break;
        }
    }
    if (result.bytes == 0) {
        return fail(ErrorCode::Format, USK_TEXT("The image is empty."));
    }
    USK_TRY(target.flush());
    USK_TRY(target.write(first.data(), firstSize, 0));
    USK_TRY(target.flush());
    result.bytesPerSecond = meter.speed(result.bytes);
    result.sha256 = QString::fromLatin1(hash.result().toHex());
    if (verify) {
        USK_TRY(verifyCopy(target, result, partOf(monitor, 0.6, 0.4)));
    }
    return result;
}

Status fillTarget(BlockTarget& target, const ErasePass& pass, bool verify, const IoMonitor& monitor)
{
    AlignedBuffer expected(CHUNK);
    PatternStream stream(pass);
    const auto writing = partOf(monitor, 0, verify ? 0.55 : 1.0);
    Meter meter(writing, target.size());
    for (quint64 offset = 0; offset < target.size();) {
        stream.next(expected);
        const auto size = std::min<qint64>(CHUNK, static_cast<qint64>(target.size() - offset));
        USK_TRY(target.write(expected.data(), size, offset));
        offset += static_cast<quint64>(size);
        USK_TRY(meter.advance(offset));
    }
    USK_TRY(target.flush());
    if (!verify) {
        return {};
    }
    AlignedBuffer actual(CHUNK);
    stream.rewind();
    const auto reading = partOf(monitor, 0.55, 0.45);
    Meter readMeter(reading, target.size());
    for (quint64 offset = 0; offset < target.size();) {
        stream.next(expected);
        const auto size = std::min<qint64>(CHUNK, static_cast<qint64>(target.size() - offset));
        const auto count = target.read(actual.data(), size, offset);
        if (!count) {
            return std::unexpected(count.error());
        }
        if (*count != size || std::memcmp(expected.data(), actual.data(), static_cast<size_t>(size)) != 0) {
            return fail(ErrorCode::Integrity,
                        {USK_TEXT("The drive still contains other data near %1. The erasure is not "
                                  "reliable: destroy the drive physically."),
                         {formatSize(offset)}});
        }
        offset += static_cast<quint64>(size);
        USK_TRY(readMeter.advance(offset));
    }
    return {};
}

Result<quint64> wipeFreeSpace(const QString& directory, const IoMonitor& monitor)
{
    struct statvfs info
    {
    };
    if (::statvfs(QFile::encodeName(directory).constData(), &info) != 0) {
        return failErrno({USK_TEXT("Cannot mount %1."), {directory}});
    }
    const quint64 available = static_cast<quint64>(info.f_bfree) * info.f_frsize;
    AlignedBuffer buffer(CHUNK);
    PatternStream stream({true, 0});
    Meter meter(monitor, available);
    std::vector<FileDescriptor> files;
    quint64 total = 0;
    // The files have no name after their creation, so an interruption leaves nothing behind.
    // Several files are needed because FAT32 limits their size.
    constexpr quint64 FILE_LIMIT = 2 * GiB;
    qint64 chunk = CHUNK;
    while (chunk >= 512) {
        const auto name = directory + QString("/.usk-wipe-%1").arg(files.size());
        FileDescriptor file(::open(QFile::encodeName(name).constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
        if (!file.isValid()) {
            break; // No room for another directory entry.
        }
        ::unlink(QFile::encodeName(name).constData());
        quint64 written = 0;
        while (chunk >= 512 && written < FILE_LIMIT) {
            stream.next(buffer);
            const auto count = ::write(file.get(), buffer.data(), static_cast<size_t>(chunk));
            if (count < 0 && errno != ENOSPC && errno != EINTR && errno != EFBIG) {
                return failErrno({USK_TEXT("Writing to the drive failed at %1."), {formatSize(total)}});
            }
            if (count <= 0) {
                chunk /= 2; // The last blocks are filled with smaller writes.
                continue;
            }
            written += static_cast<quint64>(count);
            total += static_cast<quint64>(count);
            USK_TRY(meter.advance(total));
        }
        ::fsync(file.get());
        files.push_back(std::move(file));
    }
    return total;
}

Result<CopyResult> acquire(const BlockTarget& source, int output, const IoMonitor& monitor)
{
    AlignedBuffer buffer(CHUNK);
    QCryptographicHash sha256(QCryptographicHash::Sha256);
    QCryptographicHash sha512(QCryptographicHash::Sha512);
    CopyResult result;
    Meter meter(monitor, source.size());
    while (result.bytes < source.size()) {
        const auto count = source.read(buffer.data(), CHUNK, result.bytes);
        if (!count) {
            return std::unexpected(count.error());
        }
        if (*count == 0) {
            break;
        }
        sha256.addData(buffer.data(), static_cast<int>(*count));
        sha512.addData(buffer.data(), static_cast<int>(*count));
        for (qint64 done = 0; done < *count;) {
            const auto written = ::write(output, buffer.data() + done, static_cast<size_t>(*count - done));
            if (written < 0 && errno == EINTR) {
                continue;
            }
            if (written <= 0) {
                return failErrno(USK_TEXT("The copy cannot be written. The disk may be full."));
            }
            done += written;
        }
        result.bytes += static_cast<quint64>(*count);
        USK_TRY(meter.advance(result.bytes));
    }
    if (result.bytes != source.size()) {
        return fail(ErrorCode::Io, USK_TEXT("The drive ended before its announced size."));
    }
    if (::fsync(output) != 0 && errno != EINVAL) {
        return failErrno(USK_TEXT("The copy cannot be written. The disk may be full."));
    }
    result.bytesPerSecond = meter.speed(result.bytes);
    result.sha256 = QString::fromLatin1(sha256.result().toHex());
    result.sha512 = QString::fromLatin1(sha512.result().toHex());
    return result;
}

Result<QString> hashFile(int descriptor, const IoMonitor& monitor)
{
    struct stat info
    {
    };
    ::fstat(descriptor, &info);
    AlignedBuffer buffer(CHUNK);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    Meter meter(monitor, static_cast<quint64>(info.st_size));
    for (off_t offset = 0;;) {
        const auto count = ::pread(descriptor, buffer.data(), static_cast<size_t>(CHUNK), offset);
        if (count < 0) {
            return failErrno(USK_TEXT("The image cannot be read."));
        }
        if (count == 0) {
            return QString::fromLatin1(hash.result().toHex());
        }
        hash.addData(buffer.data(), static_cast<int>(count));
        offset += count;
        USK_TRY(meter.advance(static_cast<quint64>(offset)));
    }
}

Result<CapacityResult> testCapacity(BlockTarget& target, bool complete, const IoMonitor& monitor)
{
    const quint64 blocks = target.size() / static_cast<quint64>(SAMPLE);
    if (blocks < 2) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("The drive is too small for this test."));
    }
    // The sample always contains the first and the last block, and the powers of two, which are
    // the usual sizes of the real memory of a counterfeit drive.
    std::vector<quint64> positions;
    if (complete || blocks <= 512) {
        for (quint64 i = 0; i < blocks; ++i) {
            positions.push_back(i);
        }
    } else {
        for (quint64 i = 0; i < 480; ++i) {
            positions.push_back(i * (blocks - 1) / 479);
        }
        for (quint64 power = 1; power < blocks; power *= 2) {
            positions.push_back(power);
            positions.push_back(power - 1);
        }
        std::ranges::sort(positions);
        positions.erase(std::ranges::unique(positions).begin(), positions.end());
    }

    const auto seed = QRandomGenerator::system()->generate64();
    AlignedBuffer expected(SAMPLE);
    AlignedBuffer actual(SAMPLE);
    CapacityResult result;
    result.announced = target.size();
    result.testedBlocks = static_cast<int>(positions.size());
    const quint64 total = positions.size() * static_cast<quint64>(SAMPLE);

    const auto writing = partOf(monitor, 0, 0.6);
    Meter writeMeter(writing, total);
    quint64 done = 0;
    for (const auto position : positions) {
        const auto offset = position * static_cast<quint64>(SAMPLE);
        signBlock(expected.data(), SAMPLE, offset, seed);
        USK_TRY(target.write(expected.data(), SAMPLE, offset));
        done += static_cast<quint64>(SAMPLE);
        USK_TRY(writeMeter.advance(done));
    }
    USK_TRY(target.flush());
    result.writeSpeed = writeMeter.speed(total);

    const auto reading = partOf(monitor, 0.6, 0.4);
    Meter readMeter(reading, total);
    done = 0;
    bool intact = true;
    for (const auto position : positions) {
        const auto offset = position * static_cast<quint64>(SAMPLE);
        signBlock(expected.data(), SAMPLE, offset, seed);
        const auto count = target.read(actual.data(), SAMPLE, offset);
        // A read error is a result of this test, not a failure of the program.
        if (!count || *count != SAMPLE ||
            std::memcmp(expected.data(), actual.data(), static_cast<size_t>(SAMPLE)) != 0) {
            ++result.badBlocks;
            intact = false;
        } else if (intact) {
            result.verified = offset + static_cast<quint64>(SAMPLE);
        }
        done += static_cast<quint64>(SAMPLE);
        USK_TRY(readMeter.advance(done));
    }
    result.readSpeed = readMeter.speed(total);
    if (result.isGenuine()) {
        result.verified = result.announced;
    }
    return result;
}

Result<BenchmarkResult> benchmark(const BlockTarget& target, const IoMonitor& monitor)
{
    constexpr quint64 LIMIT = 512 * MiB;
    constexpr int OPERATIONS = 1000;
    if (target.size() < static_cast<quint64>(2 * CHUNK)) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("The drive is too small for this test."));
    }
    BenchmarkResult result;
    AlignedBuffer buffer(CHUNK);

    const quint64 length = std::min(LIMIT, target.size() - target.size() % CHUNK);
    const auto sequential = partOf(monitor, 0, 0.6);
    Meter meter(sequential, length);
    QElapsedTimer clock;
    clock.start();
    quint64 offset = 0;
    while (offset < length && clock.elapsed() < 20'000) {
        const auto count = target.read(buffer.data(), CHUNK, offset);
        if (!count) {
            return std::unexpected(count.error());
        }
        offset += static_cast<quint64>(*count);
        USK_TRY(meter.advance(offset));
    }
    result.sequentialRead = meter.speed(offset);

    const auto random = partOf(monitor, 0.6, 0.4);
    Meter randomMeter(random, OPERATIONS);
    const quint64 blocks = target.size() / SMALL;
    double total = 0;
    int operations = 0;
    clock.restart();
    while (operations < OPERATIONS && clock.elapsed() < 10'000) {
        const auto position = QRandomGenerator::global()->generate64() % blocks * SMALL;
        QElapsedTimer latency;
        latency.start();
        if (const auto count = target.read(buffer.data(), SMALL, position); !count) {
            return std::unexpected(count.error());
        }
        const double milliseconds = static_cast<double>(latency.nsecsElapsed()) / 1e6;
        total += milliseconds;
        result.slowestLatencyMs = std::max(result.slowestLatencyMs, milliseconds);
        ++operations;
        USK_TRY(randomMeter.advance(static_cast<quint64>(operations)));
    }
    result.averageLatencyMs = total / operations;
    result.randomRead = total > 0 ? 1000.0 * operations / total : 0;
    return result;
}

Result<Comparison> compareFiles(const QString& left, const QString& right, const IoMonitor& monitor)
{
    QFile first(left);
    QFile second(right);
    for (auto* file : {&first, &second}) {
        if (!file->open(QIODevice::ReadOnly)) {
            return fail(ErrorCode::Io, {USK_TEXT("Cannot open the file %1."), {file->fileName()}}, file->errorString());
        }
    }
    Comparison result;
    result.leftSize = static_cast<quint64>(first.size());
    result.rightSize = static_cast<quint64>(second.size());
    const auto common = std::min(result.leftSize, result.rightSize);
    result.firstDifference = common;
    Meter meter(monitor, common);
    for (quint64 offset = 0; offset < common;) {
        const auto wanted = std::min<qint64>(CHUNK, static_cast<qint64>(common - offset));
        const auto a = first.read(wanted);
        const auto b = second.read(wanted);
        if (a.size() != wanted || b.size() != wanted) {
            return fail(ErrorCode::Io, USK_TEXT("The image cannot be read."));
        }
        for (qint64 block = 0; a != b && block < wanted; block += SMALL) {
            const auto size = static_cast<size_t>(std::min(SMALL, wanted - block));
            if (std::memcmp(a.constData() + block, b.constData() + block, size) == 0) {
                continue;
            }
            if (result.differentBlocks++ == 0) {
                const auto* start = a.constData() + block;
                const auto* mismatch = std::mismatch(start, start + size, b.constData() + block).first;
                result.firstDifference = offset + static_cast<quint64>(block + (mismatch - start));
            }
        }
        offset += static_cast<quint64>(wanted);
        USK_TRY(meter.advance(offset));
    }
    result.identical = result.differentBlocks == 0 && result.leftSize == result.rightSize;
    return result;
}

} // namespace usk

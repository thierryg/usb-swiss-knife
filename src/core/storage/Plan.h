/// @file Plan.h
/// Steps of an operation.
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/common/Secret.h"
#include "core/storage/StorageRequest.h"

#include <variant>

namespace usk {

/// Releases the volumes of the drive: unmounts them and closes the encrypted ones.
struct ReleaseStep
{
};
/// Runs a system program. `secret` is written to its standard input after `request.input`.
/// `newKey` is stored in a private file in memory whose path replaces the argument "{key}".
struct CommandStep
{
    ProcessRequest request;
    Secret secret{};
    Secret newKey{};
};
/// Waits until the kernel publishes the nodes of the new partitions.
struct WaitForNodesStep
{
    QStringList nodes;
};
/// Overwrites the drive once, and optionally reads it back.
struct FillStep
{
    ErasePass pass{};
    bool verify{false};
};
/// Asks the controller of the drive to erase every block, including the spare ones.
struct HardwareEraseStep
{
};
/// Fills the free space of a volume with random data.
struct WipeFreeSpaceStep
{
    QString node;
    QString filesystem;
};
/// Writes the headers of a new VeraCrypt volume.
struct VeraCryptStep
{
    QString node;
    Secret passphrase;
};
/// Adds the description of the erasure to the result.
struct CertificateStep
{
    QString profile;
    int passes{0};
    bool verified{false};
};
/// Verifies the checksum of an image file.
struct ChecksumStep
{
    QString image;
    QString sha256;
};
/// Verifies that the files of an ISO fit in a partition, before the drive is modified.
struct CheckFilesStep
{
    QString image;
    quint64 capacity{0};
};
/// Copies an image to the drive, then reads it back.
struct WriteImageStep
{
    QString image;
    bool verify{true};
};
/// Copies the files of an ISO to a mounted partition and makes it bootable.
struct ExtractIsoStep
{
    QString image;
    QString node;
    QString label;
    bool legacyBoot{true};
    bool persistence{false};
    bool encryptedPersistence{false};
};
/// Prepares the root directory of a new Linux file system: owner and optional file.
struct PrepareRootStep
{
    QString node;
    bool giveToUser{true};
    QString fileName{};
    QByteArray content{};
};
/// Copies the drive to a file and computes its checksums.
struct AcquireStep
{
    QString output;
};
struct CapacityTestStep
{
    bool complete{false};
};
struct BenchmarkStep
{
};
/// Refuses to continue when an encrypted partition has a single passphrase left.
struct KeepOneKeyStep
{
    QString node;
};
/// Writes the cached data to the drive.
struct FlushStep
{
};

using StepAction =
    std::variant<ReleaseStep, CommandStep, WaitForNodesStep, FillStep, ChecksumStep, CheckFilesStep, WriteImageStep,
                 ExtractIsoStep, PrepareRootStep, AcquireStep, CapacityTestStep, BenchmarkStep, KeepOneKeyStep,
                 FlushStep, HardwareEraseStep, WipeFreeSpaceStep, VeraCryptStep, CertificateStep>;

/// One step, with the text displayed to the user.
struct Step
{
    Message title;
    StepAction action;
    double weight{1}; ///< Relative duration, for the progress bar.

    /// Command line for the preview. The secrets never appear.
    [[nodiscard]] QString commandLine() const;
};

/// Ordered steps, and what must always happen at the end.
struct Plan
{
    QList<Step> steps{};
    /// Encrypted volumes to close, even after a failure.
    QStringList mappings{};
};

/// Transforms a validated request into a plan (Builder and Visitor patterns).
///
/// It is a pure function: it reads nothing and changes nothing. The interface shows its result
/// before the confirmation, and the helper executes the result of the same code.
[[nodiscard]] Result<Plan> buildPlan(const StorageRequest& request, const Drive& drive);

/// Programs that a plan needs, for a clear message before the first destructive step.
[[nodiscard]] QStringList requiredPrograms(const Plan& plan);

} // namespace usk

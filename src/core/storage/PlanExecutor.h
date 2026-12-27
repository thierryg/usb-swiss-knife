/// @file PlanExecutor.h
/// Execution of a plan with the rights of root.
#pragma once

#include "core/storage/BlockInventory.h"
#include "core/storage/BlockIo.h"
#include "core/storage/Plan.h"
#include "core/storage/SystemPort.h"

#include <QJsonObject>

namespace usk {

/// Observer of the execution.
class IOperationObserver
{
public:
    virtual ~IOperationObserver() = default;
    virtual void planReady(const Plan& plan) = 0;
    virtual void stepStarted(int index) = 0;
    /// @param fraction progress of the whole operation, from 0 to 1.
    virtual void progress(double fraction, double bytesPerSecond) = 0;
    virtual void message(const Message& text) = 0;
    [[nodiscard]] virtual bool isCancelled() const = 0;
};

/// Executes a request: verification, plan, steps, then cleaning (Template Method).
class PlanExecutor
{
public:
    PlanExecutor(const IProcessRunner& runner, const IBlockInventory& inventory, ISystemPort& system,
                 IOperationObserver& observer);

    /// Returns the measurements of the operation, such as a checksum or a speed.
    [[nodiscard]] Result<QJsonObject> execute(const StorageRequest& request);

private:
    /// Reads the drives again and verifies that the drive is still the same one.
    [[nodiscard]] Result<Drive> verifyDrive() const;
    [[nodiscard]] Status checkPrograms(const Plan& plan) const;
    [[nodiscard]] IoMonitor monitor() const;

    [[nodiscard]] Status run(const ReleaseStep& step);
    [[nodiscard]] Status run(const CommandStep& step);
    [[nodiscard]] Status run(const WaitForNodesStep& step);
    [[nodiscard]] Status run(const FillStep& step);
    [[nodiscard]] Status run(const ChecksumStep& step);
    [[nodiscard]] Status run(const WriteImageStep& step);
    [[nodiscard]] Status run(const CheckFilesStep& step);
    [[nodiscard]] Status run(const ExtractIsoStep& step);
    [[nodiscard]] Status run(const PrepareRootStep& step);
    [[nodiscard]] Status run(const AcquireStep& step);
    [[nodiscard]] Status run(const CapacityTestStep& step);
    [[nodiscard]] Status run(const BenchmarkStep& step);
    [[nodiscard]] Status run(const KeepOneKeyStep& step);
    [[nodiscard]] Status run(const FlushStep& step);
    [[nodiscard]] Status run(const HardwareEraseStep& step);
    [[nodiscard]] Status run(const WipeFreeSpaceStep& step);
    [[nodiscard]] Status run(const VeraCryptStep& step);
    [[nodiscard]] Status run(const CertificateStep& step);

    const IProcessRunner& m_runner;
    const IBlockInventory& m_inventory;
    ISystemPort& m_system;
    IOperationObserver& m_observer;
    StorageRequest m_request;
    QString m_disk;
    QJsonObject m_data;
    double m_weightDone{0};
    double m_weightStep{0};
    double m_weightTotal{1};
};

} // namespace usk

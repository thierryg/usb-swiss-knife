#include "core/storage/HelperClient.h"
#include "support/Fakes.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>

using namespace usk;
using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

namespace {

class ExecutorTest : public ::testing::Test
{
protected:
    ExecutorTest()
    {
        inventory.list = {sampleDrive()};
        ON_CALL(system, lockDrive(_)).WillByDefault([this](const QString&) -> Result<Guard> {
            return Guard([this] { ++unlocked; });
        });
        ON_CALL(system, unmount(_)).WillByDefault([] { return Status{}; });
        ON_CALL(system, nodeExists(_)).WillByDefault(Return(true));
        ON_CALL(system, createKeyFile(_)).WillByDefault([](const Secret&) -> Result<Mount> {
            return Mount{"/run/key"};
        });
    }
    Result<QJsonObject> execute(StorageOperation operation)
    {
        return PlanExecutor(runner, inventory, system, observer)
            .execute({sampleDrive().identity, std::move(operation)});
    }
    /// Commands that change something.
    [[nodiscard]] QStringList changes() const
    {
        return runner.lines().filter(QRegularExpression("^(wipefs|sfdisk|mkfs|cryptsetup)"));
    }

    FakeRunner runner;
    FakeBlockInventory inventory;
    NiceMock<MockSystemPort> system;
    RecordingObserver observer;
    int unlocked{0};
};

} // namespace

TEST_F(ExecutorTest, StopsWhenAnotherDriveTookTheName)
{
    inventory.list[0].identity.serial = "OTHER";
    const auto result = execute(DeletePartitionRequest{1});
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, ErrorCode::Unsafe);
    EXPECT_TRUE(changes().isEmpty());
}

TEST_F(ExecutorTest, StopsWhenTheDriveIsReplacedBetweenTwoSteps)
{
    inventory.onCall = [this](int call) {
        if (call == 3) {
            inventory.list[0].identity.diskSequence = 43;
        }
    };
    const auto result = execute(DeletePartitionRequest{1});
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, ErrorCode::Unsafe);
    EXPECT_FALSE(changes().join(' ').contains("sfdisk"));
    EXPECT_EQ(unlocked, 1);
}

TEST_F(ExecutorTest, MissingProgramsAreDetectedBeforeTheFirstChange)
{
    runner.setMissing({"mkfs.btrfs"});
    PartitionSpec spec;
    spec.filesystem = "btrfs";
    const auto result = execute(LayoutRequest{PartitionTable::Gpt, EraseMethod::Quick, {spec}});
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, ErrorCode::NotFound);
    EXPECT_TRUE(changes().isEmpty());
    EXPECT_EQ(unlocked, 0);
}

TEST_F(ExecutorTest, UnmountsBeforeTheChanges)
{
    EXPECT_CALL(system, unmount(QString("/media/user/PUBLIC")));
    (void)execute(DeletePartitionRequest{1});
    EXPECT_TRUE(changes().join('\n').contains("sfdisk --quiet --delete /dev/sdz 1"));
}

TEST_F(ExecutorTest, AVolumeInUseStopsTheOperation)
{
    EXPECT_CALL(system, unmount(_)).WillOnce([] { return Status(fail(ErrorCode::Conflict, "busy")); });
    EXPECT_FALSE(execute(DeletePartitionRequest{1}));
    EXPECT_TRUE(changes().isEmpty());
}

TEST_F(ExecutorTest, StopsAfterAFailedCommand)
{
    runner.answer("wipefs", {}, 1, "wipefs: I/O error");
    const auto result = execute(DeletePartitionRequest{1});
    ASSERT_FALSE(result);
    EXPECT_TRUE(result.error().details.contains("I/O error"));
    EXPECT_FALSE(changes().join(' ').contains("sfdisk"));
    EXPECT_EQ(unlocked, 1); // The lock is always released.
}

TEST_F(ExecutorTest, WaitsForThePartitionsAfterTheRelease)
{
    int unlockedBefore = -1;
    runner.onRun([&](const ProcessRequest& request) {
        if (request.program == "udevadm" && request.arguments.value(0) == "settle") {
            unlockedBefore = unlocked;
        }
    });
    (void)execute(DeletePartitionRequest{1});
    EXPECT_EQ(unlockedBefore, 1);
}

TEST_F(ExecutorTest, Cancellation)
{
    observer.cancelAfter = 1;
    const auto result = execute(DeletePartitionRequest{1});
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, ErrorCode::Cancelled);
    EXPECT_FALSE(changes().join(' ').contains("sfdisk"));
}

TEST_F(ExecutorTest, TheLastPassphraseIsKept)
{
    const LuksKeyRequest request{2, LuksKeyRequest::Action::Remove, Secret(QByteArray("the passphrase")), {}};
    runner.answer("cryptsetup luksDump", "Version: 2\nKeyslots:\n  0: luks2\n\tKey: 512 bits\n");
    auto result = execute(request);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, ErrorCode::Unsafe);
    EXPECT_FALSE(changes().join('\n').contains("luksRemoveKey"));
    runner.answer("cryptsetup luksDump", "Keyslots:\n  0: luks2\n  1: luks2\n");
    result = execute(request);
    EXPECT_TRUE(result) << why(result);
    EXPECT_TRUE(changes().join('\n').contains("luksRemoveKey"));
}

TEST_F(ExecutorTest, SecretsAreNeverArguments)
{
    runner.answer("cryptsetup luksDump", "Keyslots:\n  0: luks2\n  1: luks2\n");
    (void)execute(LuksKeyRequest{2, LuksKeyRequest::Action::Change, Secret(QByteArray("the old passphrase")),
                                 Secret(QByteArray("the new passphrase"))});
    EXPECT_FALSE(runner.lines().join('\n').contains("the old passphrase"));
    EXPECT_FALSE(runner.lines().join('\n').contains("the new passphrase"));
}

namespace {

/// Runs the fake helper and collects the signals.
struct Conversation
{
    QList<Message> steps;
    QStringList log;
    QJsonObject result;
    std::optional<Error> error;
    int finished{0};

    explicit Conversation(const QStringList& command, bool cancel = false)
    {
        const SystemProcessRunner runner;
        HelperClient client(runner);
        QEventLoop loop;
        client.setCommand(command);
        QObject::connect(&client, &HelperClient::planned, [&](const auto& planned) { steps = planned; });
        QObject::connect(&client, &HelperClient::logged, [&](const Message& text) { log << text.english(); });
        QObject::connect(&client, &HelperClient::progressed, [&] {
            if (cancel) {
                client.cancel();
            }
        });
        QObject::connect(&client, &HelperClient::succeeded, [&](const QJsonObject& data) {
            result = data;
            ++finished;
            loop.quit();
        });
        QObject::connect(&client, &HelperClient::failed, [&](const Error& problem) {
            error = problem;
            ++finished;
            loop.quit();
        });
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        QTimer::singleShot(0, &client, [&] { client.start({sampleDrive().identity, BenchmarkRequest{}}); });
        loop.exec();
        QElapsedTimer clock; // A second signal would be an error.
        clock.start();
        while (client.isRunning() && clock.elapsed() < 5000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }
};

} // namespace

TEST(HelperClientTest, Success)
{
    const Conversation talk({"python3", USK_FAKE_HELPER, "success"});
    ASSERT_FALSE(talk.error) << talk.error->english().toStdString();
    EXPECT_EQ(talk.steps.size(), 2);
    EXPECT_EQ(talk.log, QStringList{"A note about the drive"});
    EXPECT_EQ(talk.result["operation"].toString(), "benchmark");
    EXPECT_EQ(talk.finished, 1);
}

TEST(HelperClientTest, Failure)
{
    const Conversation talk({"python3", USK_FAKE_HELPER, "failure"});
    ASSERT_TRUE(talk.error);
    EXPECT_EQ(talk.error->message.english(), "Writing failed.");
    EXPECT_EQ(talk.error->details, "Input/output error");
    EXPECT_EQ(talk.finished, 1);
}

TEST(HelperClientTest, RefusedAuthentication)
{
    const Conversation talk({"python3", USK_FAKE_HELPER, "denied"});
    ASSERT_TRUE(talk.error);
    EXPECT_EQ(talk.error->code, ErrorCode::Denied);
    EXPECT_EQ(talk.finished, 1);
}

TEST(HelperClientTest, Cancellation)
{
    const Conversation talk({"python3", USK_FAKE_HELPER, "wait"}, true);
    ASSERT_TRUE(talk.error);
    EXPECT_EQ(talk.error->code, ErrorCode::Cancelled);
}

TEST(HelperClientTest, UnexpectedEndAndMissingProgram)
{
    EXPECT_TRUE(Conversation({"python3", USK_FAKE_HELPER, "garbage"}).error);
    EXPECT_TRUE(Conversation({"/nonexistent/helper"}).error);
}

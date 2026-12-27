#include "core/common/FileSystem.h"
#include "core/common/Secret.h"
#include "core/common/Units.h"
#include "support/Fakes.h"

#include <QElapsedTimer>
#include <QFileInfo>

#include <atomic>

using namespace usk;
using namespace std::chrono_literals;

TEST(MessageTest, ReplacesTheArgumentsOnce)
{
    const Message message("%1 is on %2", {"100%2", "sdb"});
    EXPECT_EQ(message.english(), "100%2 is on sdb"); // An argument is never expanded again.
    EXPECT_EQ(Message("%3 stays", {"a"}).english(), "%3 stays");
    EXPECT_EQ(Message("100 %", {"a"}).english(), "100 %");
}

TEST(MessageTest, SurvivesJson)
{
    const Message message("Hello %1", {"été"});
    EXPECT_EQ(Message::fromJson(message.toJson()), message);
}

struct SizeCase
{
    const char* text;
    std::optional<quint64> bytes;
};
class ParseSizeTest : public ::testing::TestWithParam<SizeCase>
{
};
TEST_P(ParseSizeTest, ReadsTheUnit)
{
    EXPECT_EQ(parseSize(GetParam().text), GetParam().bytes) << GetParam().text;
}
INSTANTIATE_TEST_SUITE_P(Sizes, ParseSizeTest,
                         ::testing::Values(SizeCase{"0", 0}, SizeCase{"512", 512}, SizeCase{"1K", 1024},
                                           SizeCase{"1KB", 1000}, SizeCase{"1 KiB", 1024}, SizeCase{"4G", 4 * GiB},
                                           SizeCase{"1.5 M", 3 * MiB / 2}, SizeCase{"1,5 Go", 1'500'000'000},
                                           SizeCase{"4 Gio", 4 * GiB}, SizeCase{"2 tb", 2'000'000'000'000ULL},
                                           SizeCase{"", std::nullopt}, SizeCase{"-1", std::nullopt},
                                           SizeCase{"4X", std::nullopt}, SizeCase{"4 G B", std::nullopt},
                                           SizeCase{"99999999999T", std::nullopt}));

TEST(UnitsTest, Durations)
{
    EXPECT_EQ(formatDuration(5), "5 s");
    EXPECT_EQ(formatDuration(65), "1 min 05 s");
    EXPECT_EQ(formatDuration(3700), "1 h 01 min");
}

TEST(SecretTest, CopiesAreIndependent)
{
    const Secret first(QByteArray("passphrase"));
    Secret second = first;
    second = Secret(QByteArray("other"));
    EXPECT_EQ(first.reveal(), "passphrase");
    EXPECT_EQ(second.reveal(), "other");
    Secret moved = std::move(second);
    EXPECT_EQ(moved.reveal(), "other");
}

TEST(SecretTest, WipesTheBytes)
{
    QByteArray bytes("secret");
    wipeBytes(bytes);
    EXPECT_FALSE(bytes.contains("secret"));
}

TEST(SecretTest, Strength)
{
    EXPECT_EQ(estimateStrength("").score, 0);
    EXPECT_LE(estimateStrength("aaaaaaaaaaaaaaaa").score, 1);
    EXPECT_LE(estimateStrength("password").score, 1);
    EXPECT_GE(estimateStrength("violet Ridge 47 combine tractor!").score, 3);
}

TEST(SecretTest, RecoveryKeysAreRandomAndReadable)
{
    const auto key = generateRecoveryKey();
    EXPECT_NE(key, generateRecoveryKey());
    EXPECT_GE(estimateStrength(key).score, 4);
    for (const char ambiguous : {'I', 'O', '0', '1'}) {
        EXPECT_FALSE(key.contains(ambiguous)) << key.toStdString();
    }
}

TEST(ProcessRunnerTest, ReturnsTheOutputAndTheCode)
{
    const SystemProcessRunner runner;
    const auto output = runner.run({"sh", {"-c", "cat; echo problem >&2; exit 3"}, "input"});
    ASSERT_TRUE(output) << why(output);
    EXPECT_EQ(output->standardOutput, "input");
    EXPECT_EQ(output->errorText(), "problem");
    EXPECT_EQ(output->exitCode, 3);
    const auto checked = runner.runChecked({"sh", {"-c", "echo problem >&2; exit 3"}});
    ASSERT_FALSE(checked);
    EXPECT_EQ(checked.error().code, ErrorCode::Process);
    EXPECT_TRUE(checked.error().details.contains("problem"));
}

TEST(ProcessRunnerTest, MissingProgram)
{
    const SystemProcessRunner runner;
    EXPECT_EQ(runner.run({"this-program-does-not-exist"}).error().code, ErrorCode::NotFound);
    EXPECT_TRUE(runner.findExecutable("this-program-does-not-exist").isEmpty());
    EXPECT_FALSE(runner.findExecutable("sh").isEmpty());
}

TEST(ProcessRunnerTest, TimeoutAndCancellationStopTheProcess)
{
    const SystemProcessRunner runner;
    QElapsedTimer clock;
    clock.start();
    EXPECT_EQ(runner.run({"sleep", {"20"}, {}, 100ms}).error().code, ErrorCode::Timeout);
    const std::atomic<bool> cancelled{true};
    EXPECT_EQ(runner.run({"sleep", {"20"}, {}, 20s, [&] { return cancelled.load(); }}).error().code,
              ErrorCode::Cancelled);
    EXPECT_LT(clock.elapsed(), 8000);
}

TEST(ProcessRunnerTest, UsesEnglishOutput)
{
    const auto output = SystemProcessRunner().run({"sh", {"-c", "echo $LC_ALL"}});
    ASSERT_TRUE(output);
    EXPECT_TRUE(output->text().startsWith("C"));
}

TEST(FileSystemTest, PrivateFiles)
{
    const QTemporaryDir directory;
    const auto path = directory.filePath("a/b/secret.json");
    ASSERT_TRUE(writePrivateFile(path, "one"));
    ASSERT_TRUE(writePrivateFile(path, "two"));
    EXPECT_EQ(readBytes(path), "two");
    EXPECT_EQ(QFileInfo(path).permissions() & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
    EXPECT_FALSE(writePrivateFile("/proc/impossible/file", "x"));
}

TEST(FileSystemTest, MissingFilesGiveDefaults)
{
    EXPECT_TRUE(readBytes("/nonexistent").isEmpty());
    EXPECT_EQ(readNumber("/nonexistent", 10, 7), 7U);
    const QTemporaryDir directory;
    writeFile(directory.filePath("n"), "1f\n");
    EXPECT_EQ(readNumber(directory.filePath("n"), 16), 0x1fU);
}

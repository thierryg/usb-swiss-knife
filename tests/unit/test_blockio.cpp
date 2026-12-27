#include "core/common/FileSystem.h"
#include "core/common/Units.h"
#include "core/storage/BlockIo.h"
#include "core/storage/ImageInspector.h"
#include "core/storage/IsoExtractor.h"
#include "core/storage/VeraCryptFormat.h"
#include "support/Fakes.h"

#include <QCryptographicHash>
#include <QFile>
#include <QRandomGenerator>

#include <archive.h>
#include <archive_entry.h>

#include <fcntl.h>

using namespace usk;

namespace {

QByteArray randomBytes(qsizetype size, quint32 seed = 1)
{
    QByteArray bytes(size, Qt::Uninitialized);
    QRandomGenerator generator(seed);
    generator.generate(reinterpret_cast<quint32*>(bytes.data()),
                       reinterpret_cast<quint32*>(bytes.data() + size / 4 * 4));
    return bytes;
}

QString sha256(const QByteArray& data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

class BlockIoTest : public ::testing::Test
{
protected:
    /// Regular file that plays the role of a drive.
    [[nodiscard]] BlockTarget drive(const QByteArray& content)
    {
        writeFile(path("drive"), content);
        auto target = BlockTarget::open(path("drive"), BlockTarget::Mode::ReadWrite);
        EXPECT_TRUE(target) << why(target);
        return std::move(*target);
    }
    [[nodiscard]] QByteArray content() const { return readBytes(path("drive"), 1 << 30); }
    [[nodiscard]] QString path(const char* name) const { return m_directory.filePath(name); }
    [[nodiscard]] FileDescriptor file(const QString& name, int flags = O_RDONLY) const
    {
        return FileDescriptor(::open(name.toUtf8().constData(), flags | O_CLOEXEC, 0600));
    }

    QTemporaryDir m_directory;
};

/// Creates an ISO with the program that every distribution of Linux has.
bool createIso(const QString& path, const QMap<QString, QByteArray>& files, const QString& label)
{
    auto* writer = archive_write_new();
    archive_write_set_format_iso9660(writer);
    archive_write_set_options(writer, ("volume-id=" + label).toUtf8().constData());
    if (archive_write_open_filename(writer, path.toUtf8().constData()) != ARCHIVE_OK) {
        return false;
    }
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        auto* entry = archive_entry_new();
        archive_entry_set_pathname(entry, it.key().toUtf8().constData());
        archive_entry_set_size(entry, it->size());
        archive_entry_set_filetype(entry, AE_IFREG);
        archive_entry_set_perm(entry, 0644);
        archive_write_header(writer, entry);
        archive_write_data(writer, it->constData(), static_cast<size_t>(it->size()));
        archive_entry_free(entry);
    }
    return archive_write_free(writer) == ARCHIVE_OK;
}

} // namespace

TEST_F(BlockIoTest, WritesAndVerifiesAnImage)
{
    const auto image = randomBytes(5 * MiB + 1000); // The end is not aligned.
    writeFile(path("image"), image);
    auto target = drive(QByteArray(8 * MiB, 'x'));
    auto source = ImageSource::open(file(path("image")));
    ASSERT_TRUE(source) << why(source);
    double last = 0;
    const auto result = writeImage(*source, target, true, {[&](double fraction, double) { last = fraction; }});
    ASSERT_TRUE(result) << why(result);
    EXPECT_EQ(result->bytes, static_cast<quint64>(image.size()));
    EXPECT_EQ(result->sha256, sha256(image));
    EXPECT_TRUE(content().startsWith(image));
    EXPECT_NEAR(last, 1, 0.01);
}

TEST_F(BlockIoTest, DecompressesWhileWriting)
{
    const auto image = randomBytes(2 * MiB);
    writeFile(path("image"), image);
    ASSERT_TRUE(SystemProcessRunner().runChecked({"gzip", {path("image")}}));
    auto target = drive(QByteArray(4 * MiB, 'x'));
    auto source = ImageSource::open(file(path("image.gz")));
    ASSERT_TRUE(source) << why(source);
    EXPECT_TRUE(source->isCompressed());
    ASSERT_TRUE(writeImage(*source, target, true, {}));
    EXPECT_TRUE(content().startsWith(image));
}

TEST_F(BlockIoTest, RefusesAnImageThatIsTooLarge)
{
    writeFile(path("image"), randomBytes(2 * MiB));
    auto target = drive(QByteArray(MiB, 'x'));
    auto source = ImageSource::open(file(path("image")));
    EXPECT_FALSE(writeImage(*source, target, true, {}));
}

TEST_F(BlockIoTest, CancelsAndReportsIt)
{
    writeFile(path("image"), randomBytes(2 * MiB));
    auto target = drive(QByteArray(4 * MiB, 'x'));
    auto source = ImageSource::open(file(path("image")));
    const auto result = writeImage(*source, target, true, {{}, [] { return true; }});
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, ErrorCode::Cancelled);
}

TEST_F(BlockIoTest, ErasesEveryByte)
{
    for (const auto& pass : {ErasePass{false, 0x00}, ErasePass{false, 0xaa}}) {
        auto target = drive(randomBytes(3 * MiB + 512));
        const auto status = fillTarget(target, pass, true, {});
        ASSERT_TRUE(status) << why(status);
        EXPECT_EQ(content(), QByteArray(3 * MiB + 512, static_cast<char>(pass.pattern)));
    }
    auto target = drive(QByteArray(3 * MiB, '\0'));
    ASSERT_TRUE(fillTarget(target, {true, 0}, true, {}));
    const auto first = content();
    EXPECT_GT(qCompress(first).size(), first.size() * 9 / 10); // Random data cannot be compressed.
    ASSERT_TRUE(fillTarget(target, {true, 0}, false, {}));
    EXPECT_NE(content(), first);
}

TEST_F(BlockIoTest, AcquiresWithBothChecksums)
{
    const auto data = randomBytes(3 * MiB + 512);
    const auto source = drive(data);
    const auto output = file(path("copy"), O_RDWR | O_CREAT);
    const auto result = acquire(source, output.get(), {});
    ASSERT_TRUE(result) << why(result);
    EXPECT_EQ(readBytes(path("copy"), 1 << 30), data);
    EXPECT_EQ(result->sha256, sha256(data));
    EXPECT_EQ(result->sha512, QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha512).toHex()));
}

TEST_F(BlockIoTest, CapacityOfAGenuineDrive)
{
    auto target = drive(QByteArray(16 * MiB, '\0'));
    const auto result = testCapacity(target, true, {});
    ASSERT_TRUE(result) << why(result);
    EXPECT_TRUE(result->isGenuine());
    EXPECT_EQ(result->announced, 16 * MiB);
}

TEST_F(BlockIoTest, ComparesFiles)
{
    auto data = randomBytes(MiB);
    writeFile(path("a"), data);
    writeFile(path("b"), data);
    EXPECT_TRUE(compareFiles(path("a"), path("b"), {})->identical);
    data[5000] = static_cast<char>(data[5000] + 1);
    data.append("more");
    writeFile(path("b"), data);
    const auto result = compareFiles(path("a"), path("b"), {});
    ASSERT_TRUE(result);
    EXPECT_FALSE(result->identical);
    EXPECT_EQ(result->firstDifference, 5000U);
    EXPECT_EQ(result->rightSize, MiB + 4);
    EXPECT_FALSE(compareFiles(path("a"), "/nonexistent", {}));
}

TEST_F(BlockIoTest, HashesAFile)
{
    writeFile(path("a"), "abc");
    const auto input = file(path("a"));
    EXPECT_EQ(hashFile(input.get(), {}).value(), sha256("abc"));
}

TEST(VeraCryptTest, HeaderRoundTrip)
{
    const VeraCryptHeader header{100 * MiB, 512, randomBytes(64)};
    const Secret secret(QByteArray("correct horse battery staple"));
    const auto encoded = encodeVeraCryptHeader(header, secret, randomBytes(64, 2));
    ASSERT_TRUE(encoded) << why(encoded);
    EXPECT_EQ(encoded->size(), 512);
    EXPECT_FALSE(encoded->contains("VERA")); // Nothing identifies the volume.
    const auto decoded = decodeVeraCryptHeader(*encoded, secret);
    ASSERT_TRUE(decoded) << why(decoded);
    EXPECT_EQ(decoded->masterKey, header.masterKey);
    EXPECT_EQ(decoded->volumeSize, header.volumeSize);
    EXPECT_FALSE(decodeVeraCryptHeader(*encoded, Secret(QByteArray("wrong passphrase"))));
    EXPECT_FALSE(decodeVeraCryptHeader(encoded->left(100), secret));
}

TEST_F(BlockIoTest, VeraCryptVolumeIsReadByCryptsetup)
{
    if (SystemProcessRunner().findExecutable("cryptsetup").isEmpty()) {
        GTEST_SKIP() << "cryptsetup is not installed";
    }
    auto target = drive(QByteArray(4 * MiB, '\0'));
    ASSERT_TRUE(createVeraCryptVolume(target, Secret(QByteArray("correct horse battery staple"))));
    const auto dump = SystemProcessRunner().run({"cryptsetup",
                                                 {"tcryptDump", "--veracrypt", path("drive")},
                                                 "correct horse battery staple",
                                                 std::chrono::seconds(50)});
    ASSERT_TRUE(dump) << why(dump);
    if (dump->errorText().contains("ermission")) {
        GTEST_SKIP() << dump->errorText().toStdString();
    }
    EXPECT_TRUE(dump->text().contains("xts", Qt::CaseInsensitive)) << dump->errorText().toStdString();
}

TEST_F(BlockIoTest, InspectsImages)
{
    ASSERT_TRUE(createIso(path("debian.iso"),
                          {{"live/vmlinuz", "k"},
                           {"live/filesystem.squashfs", "s"},
                           {"EFI/boot/bootx64.efi", "e"},
                           {".disk/info", "Debian GNU/Linux 13"}},
                          "DEBIAN"));
    const auto debian = inspectImage(path("debian.iso"));
    ASSERT_TRUE(debian) << why(debian);
    EXPECT_EQ(debian->kind, ImageInfo::Kind::Iso);
    EXPECT_EQ(debian->family, ImageInfo::Family::Debian);
    EXPECT_TRUE(debian->uefi);
    EXPECT_FALSE(debian->hybrid);
    EXPECT_TRUE(debian->supportsPersistence());
    EXPECT_EQ(debian->volumeLabel, "DEBIAN");

    ASSERT_TRUE(createIso(path("windows.iso"),
                          {{"sources/install.wim", "w"}, {"efi/boot/bootx64.efi", "e"}, {"bootmgr", "b"}}, "WIN"));
    EXPECT_EQ(inspectImage(path("windows.iso"))->family, ImageInfo::Family::Windows);

    QByteArray disk(MiB, '\0');
    disk[446 + 4] = 0x0c;
    disk[446 + 8] = 0x08;
    disk[446 + 12] = 0x10;
    disk[510] = 0x55;
    disk[511] = static_cast<char>(0xaa);
    writeFile(path("disk.img"), disk);
    EXPECT_EQ(inspectImage(path("disk.img"))->kind, ImageInfo::Kind::DiskImage);

    writeFile(path("notes.txt"), "This is a text and not a system.");
    const auto text = inspectImage(path("notes.txt"));
    EXPECT_TRUE(!text || (!text->canCopyBytes() && !text->canExtract()));
    EXPECT_FALSE(inspectImage("/nonexistent.iso"));
}

TEST_F(BlockIoTest, ExtractsAndPatchesTheFiles)
{
    writeFile(path("iso/boot/grub/grub.cfg"), "linux /live/vmlinuz boot=live\n");
    writeFile(path("iso/live/vmlinuz"), randomBytes(100'000));
    QFile::link("/etc/passwd", path("iso/outside")); // A link must not copy a file of the computer.
    QFile::link("live/vmlinuz", path("iso/kernel"));
    QDir().mkpath(path("usb"));
    const FakeRunner runner;
    const IsoExtractor extractor(runner, BootConfigPatcher({true, false, {}, {}}), [](const Message&) {});
    ASSERT_TRUE(extractor.copy(path("iso"), path("usb"), {})) << why(extractor.copy(path("iso"), path("usb"), {}));
    EXPECT_EQ(readBytes(path("usb/boot/grub/grub.cfg")), "linux /live/vmlinuz boot=live persistence\n");
    EXPECT_EQ(readBytes(path("usb/kernel")), readBytes(path("iso/live/vmlinuz")));
    EXPECT_FALSE(QFile::exists(path("usb/outside")));
    EXPECT_TRUE(extractor.check(path("iso"), 10 * MiB));
    EXPECT_FALSE(extractor.check(path("iso"), 100'000));
}

TEST_F(BlockIoTest, LargeFilesNeedAnotherMethod)
{
    writeFile(path("iso/large.squashfs"), "x");
    writeFile(path("win/sources/install.wim"), "x");
    for (const char* name : {"iso/large.squashfs", "win/sources/install.wim"}) {
        QFile large(path(name));
        ASSERT_TRUE(large.resize(5LL * static_cast<qint64>(GiB))); // Sparse: it uses no space.
    }
    FakeRunner runner;
    const IsoExtractor extractor(runner, BootConfigPatcher({}), {});
    EXPECT_FALSE(extractor.check(path("iso"), 100 * GiB));
    EXPECT_TRUE(extractor.check(path("win"), 100 * GiB)); // wimlib cuts this file.
    runner.setMissing({"wimlib-imagex"});
    EXPECT_EQ(extractor.check(path("win"), 100 * GiB).error().code, ErrorCode::NotFound);
}

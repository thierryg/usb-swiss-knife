#include "core/common/FileSystem.h"
#include "core/common/Units.h"
#include "core/forensics/ForensicEngine.h"
#include "support/Fakes.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QImage>
#include <QPainter>
#include <QPdfWriter>
#include <QRandomGenerator>
#include <QtEndian>

#include <algorithm>

using namespace usk;

namespace {

QImage picture()
{
    QImage image(120, 80, QImage::Format_RGB32);
    QPainter painter(&image);
    for (int x = 0; x < 120; ++x) {
        painter.fillRect(x, 0, 1, 80, QColor::fromHsv(x * 3, 200, 200));
    }
    return image;
}

QByteArray encoded(const char* format)
{
    QByteArray data;
    QBuffer buffer(&data);
    EXPECT_TRUE(picture().save(&buffer, format));
    return data;
}

QByteArray pdf()
{
    const QTemporaryDir directory;
    const auto path = directory.filePath("a.pdf");
    {
        QPdfWriter writer(path);
        writer.setTitle("Report");
        QPainter(&writer).drawRect(100, 100, 500, 500); // A text needs a graphical application.
    }
    return readBytes(path);
}

template <typename T> void put(QByteArray& data, qsizetype offset, T value)
{
    qToLittleEndian(value, data.data() + offset);
}

QByteArray wav()
{
    QByteArray data("RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x40\x1f\0\0\x80\x3e\0\0\2\0\x10\0data\0\0\0\0", 44);
    data += QByteArray(2000, 'a');
    put<quint32>(data, 4, 2036);
    put<quint32>(data, 40, 2000);
    return data;
}

/// Archive with one stored file, written by hand.
QByteArray zip(const QByteArray& name, const QByteArray& content)
{
    QByteArray local("PK\x03\x04\x14\0\0\0\0\0\0\0\0\0\0\0\0\0", 18);
    local += QByteArray(30 - local.size(), '\0');
    put<quint32>(local, 18, static_cast<quint32>(content.size()));
    put<quint32>(local, 22, static_cast<quint32>(content.size()));
    put<quint16>(local, 26, static_cast<quint16>(name.size()));
    put<quint16>(local, 28, 0);
    QByteArray central(46, '\0');
    central.replace(0, 4, "PK\x01\x02");
    put<quint32>(central, 20, static_cast<quint32>(content.size()));
    put<quint32>(central, 24, static_cast<quint32>(content.size()));
    put<quint16>(central, 28, static_cast<quint16>(name.size()));
    QByteArray end(22, '\0');
    end.replace(0, 4, "PK\x05\x06");
    put<quint16>(end, 8, 1);
    put<quint16>(end, 10, 1);
    put<quint32>(end, 12, static_cast<quint32>(central.size() + name.size()));
    put<quint32>(end, 16, static_cast<quint32>(local.size() + name.size() + content.size()));
    return local + name + content + central + name + end;
}

QByteArray noise(qsizetype size)
{
    QByteArray data(size, Qt::Uninitialized);
    QRandomGenerator generator(7);
    generator.generate(reinterpret_cast<quint32*>(data.data()), reinterpret_cast<quint32*>(data.data() + size / 4 * 4));
    return data;
}

} // namespace

struct FormatCase
{
    const char* extension;
    QByteArray (*create)();
};
class FormatTest : public ::testing::TestWithParam<FormatCase>
{
};

TEST_P(FormatTest, ComputesTheExactSize)
{
    const auto data = GetParam().create();
    ASSERT_GT(data.size(), 100);
    // The file is followed by unrelated data, as on a drive.
    const MemorySource source(QByteArray(512, 'x') + data + noise(3000));
    const auto file = FormatRegistry::instance().parse(source, 512);
    ASSERT_TRUE(file);
    EXPECT_EQ(file->extension, GetParam().extension);
    EXPECT_EQ(file->size, static_cast<quint64>(data.size()));
    EXPECT_TRUE(file->complete);
    EXPECT_FALSE(file->root.children.isEmpty());
    EXPECT_FALSE(file->root.toJson().isEmpty());
}

TEST_P(FormatTest, SurvivesDamagedData)
{
    const auto data = GetParam().create();
    QRandomGenerator generator(3);
    for (int i = 0; i < 300; ++i) {
        auto damaged = data.left(generator.bounded(static_cast<int>(data.size())));
        for (int change = 0; change < 10 && !damaged.isEmpty(); ++change) {
            damaged[generator.bounded(static_cast<int>(damaged.size()))] = static_cast<char>(generator.generate());
        }
        const MemorySource source(damaged);
        if (const auto file = FormatRegistry::instance().parse(source)) {
            EXPECT_LE(file->size, source.size());
        }
    }
}

INSTANTIATE_TEST_SUITE_P(
    Files, FormatTest,
    ::testing::Values(FormatCase{"jpg", [] { return encoded("JPG"); }},
                      FormatCase{"png", [] { return encoded("PNG"); }},
                      FormatCase{"bmp", [] { return encoded("BMP"); }}, FormatCase{"pdf", pdf}, FormatCase{"wav", wav},
                      FormatCase{"zip", [] { return zip("file.txt", QByteArray(500, 'z')); }},
                      FormatCase{"docx", [] { return zip("word/document.xml", QByteArray(500, 'w')); }},
                      FormatCase{"elf", [] { return readBytes("/usr/bin/true", 1 << 24); }}),
    [](const auto& item) { return std::string(item.param.extension); });

TEST(FormatParserTest, ReadsTheDimensionsAndTheText)
{
    const MemorySource source(encoded("PNG"));
    const auto file = FormatRegistry::instance().parse(source);
    ASSERT_TRUE(file);
    const auto* size = file->root.find("Dimensions");
    ASSERT_NE(size, nullptr);
    EXPECT_EQ(size->value, "120 × 80");
    EXPECT_FALSE(FormatRegistry::instance().parse(MemorySource("just some text")));
}

TEST(FormatParserTest, ReadsExif)
{
    // Little-endian TIFF: maker "ACME" and a GPS latitude of 48 degrees 30 minutes.
    QByteArray tiff("II\x2a\0\x08\0\0\0", 8);
    tiff += QByteArray("\x02\0", 2);
    tiff += QByteArray("\x0f\x01\x02\0\x04\0\0\0ACM\0", 12);
    tiff += QByteArray("\x25\x88\x04\0\x01\0\0\0\x26\0\0\0", 12);
    tiff += QByteArray(4, '\0');
    tiff += QByteArray("\x01\0\x02\0\x05\0\x03\0\0\0\x38\0\0\0", 14) + QByteArray(4, '\0');
    for (const quint32 value : {48U, 1U, 30U, 1U, 0U, 1U}) {
        QByteArray number(4, '\0');
        put(number, 0, value);
        tiff += number;
    }
    const auto jpeg = encoded("JPG");
    QByteArray header("\xff\xe1\0\0Exif\0\0", 10);
    qToBigEndian<quint16>(static_cast<quint16>(tiff.size() + 8), header.data() + 2);
    const MemorySource source(jpeg.left(2) + header + tiff + jpeg.mid(2));
    const auto file = FormatRegistry::instance().parse(source);
    ASSERT_TRUE(file);
    ASSERT_NE(file->root.find("Camera maker"), nullptr);
    EXPECT_EQ(file->root.find("Camera maker")->value, "ACM");
    ASSERT_NE(file->root.find("Latitude"), nullptr);
    EXPECT_EQ(file->root.find("Latitude")->value, "48.500000");
}

TEST(CarvingTest, RecoversTheFilesOfADestroyedDrive)
{
    const auto jpeg = encoded("JPG");
    const auto document = pdf();
    const auto archive = zip("a.txt", QByteArray(700, 'q'));
    QByteArray image = noise(300 * 512);
    image.replace(10 * 512, jpeg.size(), jpeg);
    image.replace(100 * 512, document.size(), document);
    image.replace(200 * 512, archive.size(), archive);
    image.replace(250 * 512, jpeg.size(), jpeg); // The same photograph twice.
    const MemorySource source(image);
    const QTemporaryDir output;
    CarveOptions options;
    options.outputDirectory = output.path();
    int found = 0;
    const auto files = carveFiles(source, options, {}, [&](const CarvedFile&) { ++found; });
    ASSERT_TRUE(files) << why(files);
    ASSERT_EQ(files->size(), 4);
    EXPECT_EQ(found, 4);
    EXPECT_EQ(files->at(0).offset, 5120U);
    EXPECT_EQ(readBytes(files->at(0).path), jpeg);
    EXPECT_EQ(readBytes(files->at(1).path), document);
    EXPECT_EQ(readBytes(files->at(2).path), archive);
    EXPECT_TRUE(files->at(3).duplicate);
    EXPECT_EQ(files->at(0).sha256,
              QString::fromLatin1(QCryptographicHash::hash(jpeg, QCryptographicHash::Sha256).toHex()));
    options.extensions = {"pdf"};
    options.outputDirectory.clear();
    EXPECT_EQ(carveFiles(source, options, {})->size(), 1);
    EXPECT_EQ(carveFiles(source, options, {{}, [] { return true; }}).error().code, ErrorCode::Cancelled);
}

TEST(CarvingTest, FilesAcrossTheBlocksOfTheReader)
{
    const auto jpeg = encoded("JPG");
    QByteArray image(9 * static_cast<int>(MiB), '\0');
    const auto offset = 4 * static_cast<int>(MiB) - 512; // The scanner reads blocks of 4 MiB.
    image.replace(offset, jpeg.size(), jpeg);
    const QTemporaryDir directory;
    writeFile(directory.filePath("image"), image);
    const auto source = FileSource::open(directory.filePath("image"));
    ASSERT_TRUE(source);
    const auto files = carveFiles(**source, {}, {});
    ASSERT_TRUE(files);
    ASSERT_EQ(files->size(), 1);
    EXPECT_EQ(files->first().offset, static_cast<quint64>(offset));
    EXPECT_EQ(files->first().size, static_cast<quint64>(jpeg.size()));
}

TEST(VolumeSearchTest, FindsADeletedPartition)
{
    const QTemporaryDir directory;
    const auto path = directory.filePath("disk.img");
    writeFile(path, {});
    ASSERT_TRUE(QFile::resize(path, 64 * static_cast<qint64>(MiB)));
    const SystemProcessRunner runner;
    if (runner.findExecutable("mkfs.ext4").isEmpty()) {
        GTEST_SKIP() << "mkfs.ext4 is not installed";
    }
    ASSERT_TRUE(runner.runChecked({"mkfs.ext4", {"-q", "-F", "-L", "LOST", "-E", "offset=8388608", path, "16M"}}));
    const auto source = FileSource::open(path);
    ASSERT_TRUE(source);
    const auto volumes = findVolumes(**source);
    ASSERT_EQ(volumes.size(), 1);
    EXPECT_EQ(volumes[0].offset, 8 * MiB);
    EXPECT_EQ(volumes[0].size, 16 * MiB);
    EXPECT_EQ(volumes[0].filesystem, "ext4");
    EXPECT_EQ(volumes[0].label, "LOST");
    EXPECT_TRUE(volumes[0].lost);
}

TEST(DeletedFilesTest, ReadsTheOutputOfFls)
{
    const auto files = DeletedFileFinder::parse("r/r * 12-128-1:\tDocuments/report.pdf\nd/d * 40:\tOld\n"
                                                "r/r * 99(realloc):\tphoto.jpg\nr/r 5:\tpresent.txt\n",
                                                4096);
    ASSERT_EQ(files.size(), 3);
    EXPECT_EQ(files[0].path, "Documents/report.pdf");
    EXPECT_EQ(files[0].inode, "12-128-1");
    EXPECT_TRUE(files[1].isDirectory);
    EXPECT_TRUE(files[2].reallocated);
}

TEST(DeletedFilesTest, NamesCannotLeaveTheDirectory)
{
    FakeRunner runner;
    runner.answer("icat", "content");
    const QTemporaryDir directory;
    const auto base = directory.filePath("out");
    const DeletedFileFinder finder(runner);
    const auto path = finder.recover("image", {"../../etc/../passwd", "12"}, base);
    ASSERT_TRUE(path) << why(path);
    EXPECT_TRUE(QDir::cleanPath(*path).startsWith(base + '/')) << path->toStdString();
    EXPECT_EQ(readBytes(*path), "content");
    EXPECT_NE(finder.recover("image", {"../../etc/../passwd", "12"}, base).value(), *path); // Never replaced.
}

TEST(SearchTest, FindsTheEncodings)
{
    const QString word = "Café";
    const auto wide = QByteArray(reinterpret_cast<const char*>(word.utf16()), word.size() * 2);
    const MemorySource source(noise(1000) + word.toUtf8() + noise(1001) + wide + noise(500));
    const auto matches = searchText(source, {"café"}, {});
    ASSERT_TRUE(matches) << why(matches);
    ASSERT_EQ(matches->size(), 2);
    EXPECT_EQ(matches->at(0).offset, 1000U);
    EXPECT_EQ(matches->at(0).text, word);
    EXPECT_TRUE(matches->at(1).utf16);
    EXPECT_EQ(matches->at(1).offset, 1000U + 5 + 1001);
    EXPECT_TRUE(searchText(source, {"café", false, true}, {})->isEmpty());
}

TEST(SearchTest, MatchesAcrossTwoBlocksAreFoundOnce)
{
    QByteArray data(9 * static_cast<int>(MiB), ' ');
    data.replace(4 * static_cast<int>(MiB) - 3, 6, "needle");
    data.replace(4 * static_cast<int>(MiB) + 100, 6, "needle");
    EXPECT_EQ(searchText(MemorySource(data), {"needle"}, {})->size(), 2);
}

TEST(SearchTest, Presets)
{
    const MemorySource source("write to john.doe@example.org or see https://example.org/a?b=1 at 192.168.1.20, "
                              "FR76 3000 6000 0112 3456 7890 189, 00:1a:2B:3c:4d:5e");
    const auto found = [&](const char* preset) {
        const auto matches = searchText(source, {searchPresets()[preset], true}, {});
        return matches && !matches->isEmpty() ? matches->first().text : QString();
    };
    EXPECT_EQ(found("email"), "john.doe@example.org");
    EXPECT_EQ(found("url"), "https://example.org/a?b=1");
    EXPECT_EQ(found("ipv4"), "192.168.1.20");
    EXPECT_EQ(found("iban"), "FR76 3000 6000 0112 3456 7890 189");
    EXPECT_EQ(found("mac"), "00:1a:2B:3c:4d:5e");
    EXPECT_FALSE(searchText(source, {"(", true}, {}));
    EXPECT_FALSE(searchText(source, {""}, {}));
}

TEST(ContentMapTest, RecognizesAnErasedDrive)
{
    EXPECT_TRUE(mapContent(MemorySource(QByteArray(static_cast<int>(MiB), '\0')), 10, {})->looksErased());
    EXPECT_TRUE(mapContent(MemorySource(noise(static_cast<int>(MiB))), 10, {})->looksErased());
    QByteArray text;
    while (text.size() < static_cast<int>(MiB)) {
        text += "Some readable text. ";
    }
    const auto map = mapContent(MemorySource(text), 10, {});
    EXPECT_FALSE(map->looksErased());
    EXPECT_EQ(map->entropy.size(), 10);
}

TEST(HexDumpTest, ShowsBytesAndText)
{
    EXPECT_EQ(hexDump(MemorySource(QByteArray("Hi\0\xff", 4)), 0, 16).simplified(), "0000000000 48 69 00 ff Hi..");
}

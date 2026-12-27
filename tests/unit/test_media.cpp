#include "core/common/FileSystem.h"
#include "core/media/AudioTypes.h"
#include "core/media/V4l2Camera.h"
#include "support/Fakes.h"

#include <QBuffer>
#include <QImage>

using namespace usk;

TEST(FrameTest, DecodesYuyv)
{
    // Two pixels, then padding: white and black.
    const QByteArray line = QByteArray::fromHex("eb80108000000000");
    const auto data = line + line;
    const auto image = decodeFrame(reinterpret_cast<const uchar*>(data.constData()), data.size(), 0x56595559, 2, 2, 8);
    ASSERT_EQ(image.size(), QSize(2, 2));
    EXPECT_GT(qGray(image.pixel(0, 0)), 230);
    EXPECT_LT(qGray(image.pixel(1, 1)), 20);
}

TEST(FrameTest, DecodesMotionJpeg)
{
    QImage picture(32, 16, QImage::Format_RGB32);
    picture.fill(Qt::red);
    QByteArray data;
    QBuffer buffer(&data);
    ASSERT_TRUE(picture.save(&buffer, "JPG"));
    const auto image =
        decodeFrame(reinterpret_cast<const uchar*>(data.constData()), data.size(), 0x47504a4d, 32, 16, 0);
    EXPECT_EQ(image.size(), QSize(32, 16));
    EXPECT_GT(qRed(image.pixel(5, 5)), 200);
}

TEST(FrameTest, TruncatedFramesAreIgnored)
{
    const QByteArray data(10, '\0');
    for (const quint32 format : {0x56595559U, 0x47504a4dU, 0x3231564eU, 0x32315559U, 0x12345678U}) {
        EXPECT_TRUE(decodeFrame(reinterpret_cast<const uchar*>(data.constData()), data.size(), format, 640, 480, 1280)
                        .isNull());
    }
}

TEST(CameraTest, FormatCode)
{
    EXPECT_EQ((PixelFormat{0x47504a4d}).code(), "MJPG");
    EXPECT_TRUE((PixelFormat{0x47504a4d}).isPreviewable());
    EXPECT_FALSE((PixelFormat{0x34363248}).isPreviewable()); // H264
}

TEST(CameraTest, OpeningSomethingElseFails)
{
    EXPECT_FALSE(V4l2Camera::open("/dev/null"));
    EXPECT_FALSE(V4l2Camera::open("/nonexistent"));
    EXPECT_TRUE(V4l2Provider("/nonexistent").cameras().isEmpty());
}

TEST(AudioTest, TonePlaysOnOneSide)
{
    const auto left = parseWav(createTone(440, 1, 0));
    ASSERT_TRUE(left) << why(left);
    EXPECT_EQ(left->channels, 2);
    EXPECT_NEAR(left->seconds(), 1, 0.01);
    EXPECT_FALSE(left->level().isSilent());
    EXPECT_FALSE(left->level().clipped);
}

TEST(AudioTest, Levels)
{
    Waveform wave{8000, 1, QList<float>(8000, 0.0F)};
    EXPECT_TRUE(wave.level().isSilent());
    wave.samples[100] = 0.5F;
    EXPECT_NEAR(wave.level().peak, -6.02, 0.05);
    wave.samples.fill(1.0F);
    EXPECT_TRUE(wave.level().clipped);
    EXPECT_EQ(wave.envelope(50).size(), 50);
    EXPECT_TRUE(Waveform().envelope(50).size() <= 50);
}

TEST(AudioTest, RefusesDamagedFiles)
{
    const auto valid = createTone(440, 0.1, 0);
    EXPECT_FALSE(parseWav({}));
    EXPECT_FALSE(parseWav("RIFFxxxxWAVE"));
    for (int size = 0; size < 60; ++size) {
        (void)parseWav(valid.left(size));
    }
}

TEST(AudioTest, ReadsTheCardsOfAlsa)
{
    const QTemporaryDir root;
    writeFile(root.filePath("proc/asound/card0/id"), "PCH\n"); // A card that is not USB has no stream file.
    writeFile(root.filePath("proc/asound/card3/id"), "C920\n");
    writeFile(root.filePath("proc/asound/card3/stream0"),
              "HD Pro Webcam C920 at usb-0000:00:14.0-2.4, high speed : USB Audio\n\nCapture:\n  Status: Stop\n"
              "  Interface 3\n    Altset 1\n    Format: S16_LE\n    Channels: 2\n    Endpoint: 0x86\n"
              "    Rates: 16000, 32000\n    Channel map: FL FR\n");
    const auto cards = AudioInventory(root.filePath("proc"), root.filePath("sys")).cards();
    ASSERT_EQ(cards.size(), 2);
    EXPECT_EQ(cards[1].id, "C920");
    EXPECT_EQ(cards[1].name, "HD Pro Webcam C920");
    ASSERT_EQ(cards[1].capture.size(), 1);
    EXPECT_EQ(cards[1].capture[0].channels, 2);
    EXPECT_EQ(cards[1].capture[0].rates, (QList<int>{16000, 32000}));
    EXPECT_TRUE(cards[1].playback.isEmpty());
}

TEST(AudioTest, Commands)
{
    AudioCard card{3, "C920"};
    card.capture = {{"S16_LE", 1, {16000}}};
    const auto record = recordCommand(card, "/tmp/file.wav", 5);
    EXPECT_EQ(record.program, "arecord");
    const auto line = record.arguments.join(' ');
    EXPECT_TRUE(line.contains("plughw:CARD=C920"));
    EXPECT_TRUE(line.contains("5"));
    EXPECT_GT(record.timeout, std::chrono::seconds(5));
    EXPECT_TRUE(playCommand("/tmp/file.wav", nullptr).arguments.contains("/tmp/file.wav"));
}

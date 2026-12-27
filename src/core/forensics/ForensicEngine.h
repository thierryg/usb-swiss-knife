/// @file ForensicEngine.h
/// Search and recovery of data in the image of a drive.
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/forensics/FormatParser.h"
#include "core/storage/BlockIo.h"

#include <QMap>
#include <QStringList>

namespace usk {

/// A partition or a file system found in the image.
struct FoundVolume
{
    quint64 offset{0};
    quint64 size{0};
    QString filesystem{};
    QString label{};
    bool lost{false}; ///< Absent from the partition table: deleted or overwritten.
};

/// Reads the partition tables (MBR and GPT), then searches the headers of file systems at the
/// usual positions, like TestDisk.
[[nodiscard]] QList<FoundVolume> findVolumes(const IByteSource& source);

/// A file recovered from its content.
struct CarvedFile
{
    quint64 offset{0};
    quint64 size{0};
    QString format{};
    QString extension{};
    bool complete{true};
    QString path{}; ///< Written file. Empty when it was only listed.
    QString sha256{};
    bool duplicate{false};
};

struct CarveOptions
{
    QStringList extensions{};  ///< Empty: every format.
    int alignment{512};        ///< Files start at the beginning of a sector.
    QString outputDirectory{}; ///< Empty: only lists the files.
    quint64 maximumFileSize{4 * 1024ULL * 1024 * 1024};
    int maximumFiles{100'000};
};

/// Recovers files without the file system, like PhotoRec and Foremost: the header gives the
/// format, and the parser of this format computes the size.
///
/// A file that is stored in several fragments is only recovered up to its first fragment.
[[nodiscard]] Result<QList<CarvedFile>> carveFiles(const IByteSource& source, const CarveOptions& options,
                                                   const IoMonitor& monitor,
                                                   const std::function<void(const CarvedFile&)>& found = {});

/// A deleted file that is still described by the file system.
struct DeletedFile
{
    QString path;
    QString inode;
    quint64 volumeOffset{0};
    bool isDirectory{false};
    bool reallocated{false}; ///< Its content is probably replaced by another file.
};

/// Lists and recovers deleted files with their names (Adapter of The Sleuth Kit: fls and icat).
class DeletedFileFinder
{
public:
    explicit DeletedFileFinder(const IProcessRunner& runner) : m_runner(runner) {}

    [[nodiscard]] bool isAvailable() const { return !m_runner.findExecutable("fls").isEmpty(); }
    [[nodiscard]] Result<QList<DeletedFile>> list(const QString& image, const FoundVolume& volume) const;
    /// Writes a file below a directory. Returns its path.
    [[nodiscard]] Result<QString> recover(const QString& image, const DeletedFile& file,
                                          const QString& directory) const;
    [[nodiscard]] static QList<DeletedFile> parse(const QString& text, quint64 volumeOffset);

private:
    const IProcessRunner& m_runner;
};

/// An occurrence of a text.
struct TextMatch
{
    quint64 offset{0};
    QString text{};
    bool utf16{false};
};

struct SearchOptions
{
    QString pattern; ///< Text, or regular expression.
    bool regularExpression{false};
    bool caseSensitive{false};
    int maximumMatches{10'000};
};

/// Ready-made expressions: "email", "url", "ipv4", "iban", "mac".
[[nodiscard]] const QMap<QString, QString>& searchPresets();

/// Searches a text in the whole image, in UTF-8 and in UTF-16, including the free space.
[[nodiscard]] Result<QList<TextMatch>> searchText(const IByteSource& source, const SearchOptions& options,
                                                  const IoMonitor& monitor);

/// Nature of the content of a drive.
struct ContentMap
{
    QList<float> entropy{}; ///< From 0 (constant) to 8 (random), one value for each part.
    double empty{0};        ///< Share of blocks that contain a single repeated byte.
    double random{0};       ///< Share of blocks that look encrypted, compressed or random.
    double data{0};         ///< Share of other blocks: probably readable data.

    /// True when no readable data was seen, for example after an erasure.
    [[nodiscard]] bool looksErased() const { return data == 0 && (empty >= 1 || random >= 1); }
};

/// Measures the entropy. Shows the empty, encrypted and readable areas.
[[nodiscard]] Result<ContentMap> mapContent(const IByteSource& source, int parts, const IoMonitor& monitor);

} // namespace usk

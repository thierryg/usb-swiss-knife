#include "gui/pages/ForensicsPage.h"

#include "core/common/Units.h"
#include "gui/Theme.h"
#include "gui/dialogs/OperationDialog.h"
#include "gui/pages/StoragePage.h"
#include "gui/widgets/Charts.h"
#include "gui/widgets/Widgets.h"

#include <QCheckBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QTabWidget>
#include <QTreeWidget>

#include <functional>

namespace usk {
namespace {

QTreeWidget* createTable(const char* name, const QStringList& columns)
{
    auto* table = new QTreeWidget;
    table->setObjectName(name);
    table->setHeaderLabels(columns);
    table->setRootIsDecorated(false);
    table->setUniformRowHeights(true);
    table->header()->setSectionResizeMode(QHeaderView::Interactive);
    table->setColumnWidth(0, 170);
    return table;
}

/// Text that is safe to display: the evidence can contain control characters.
QString printable(QString text)
{
    for (auto& character : text) {
        if (!character.isPrint()) {
            character = u'·';
        }
    }
    return text;
}

} // namespace

ForensicsPage::ForensicsPage(AppModel& model, QWidget* parent) : QWidget(parent), m_model(model)
{
    setObjectName("page");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(10);
    auto* heading = textLabel(tr("Data recovery and analysis"));
    heading->setObjectName("pageTitle");
    layout->addWidget(heading);
    layout->addWidget(mutedLabel(tr("Works on an image of the drive, which is never modified. Stop using the drive as "
                                    "soon as files are lost, and never recover them to the same drive.")));
    auto* row = new QHBoxLayout;
    m_source = new QLineEdit;
    m_source->setObjectName("source");
    m_source->setPlaceholderText(tr("Image of a drive, or any file"));
    m_source->setAccessibleName(tr("Image or file"));
    auto* browse = new QPushButton(tr("Browse…"));
    auto* create = new QPushButton(tr("Create an image of a drive…"));
    row->addWidget(m_source, 1);
    row->addWidget(browse);
    row->addWidget(create);
    layout->addLayout(row);

    m_tabs = new QTabWidget;
    m_tabs->setObjectName("forensicTabs");
    m_tabs->addTab(createVolumesTab(), tr("Partitions"));
    m_tabs->addTab(createDeletedTab(), tr("Deleted files"));
    m_tabs->addTab(createCarvingTab(), tr("Recovery by content"));
    m_tabs->addTab(createSearchTab(), tr("Text search"));
    m_tabs->addTab(createStructureTab(), tr("Structure"));
    m_tabs->addTab(createMapTab(), tr("Data map"));
    layout->addWidget(m_tabs, 1);

    auto* bottom = new QHBoxLayout;
    m_status = mutedLabel({});
    m_status->setObjectName("forensicStatus");
    m_progress = new QProgressBar;
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);
    m_progress->setFixedWidth(180);
    m_stop = new QPushButton(tr("Stop"));
    bottom->addWidget(m_status, 1);
    bottom->addWidget(m_progress);
    bottom->addWidget(m_stop);
    layout->addLayout(bottom);

    connect(browse, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, tr("Select an image or a file"));
        if (!path.isEmpty()) {
            setSource(path);
        }
    });
    connect(create, &QPushButton::clicked, this, &ForensicsPage::acquire);
    connect(m_stop, &QPushButton::clicked, this, [this] { *m_cancel = true; });
    setBusy(false);
}

ForensicsPage::~ForensicsPage()
{
    *m_cancel = true;
}

void ForensicsPage::setSource(const QString& path)
{
    m_source->setText(path);
}

void ForensicsPage::setBusy(bool busy)
{
    m_tabs->setEnabled(!busy);
    m_progress->setVisible(busy);
    m_progress->setValue(0);
    m_stop->setVisible(busy);
}

void ForensicsPage::setStatus(const QString& text)
{
    m_status->setText(text);
}

template <typename Work, typename Done> void ForensicsPage::analyze(Work work, Done done)
{
    m_cancel = createCancelFlag();
    setBusy(true);
    setStatus(tr("Analyzing…"));
    QPointer<ForensicsPage> guard(this);
    IoMonitor monitor;
    monitor.cancelled = [flag = m_cancel] { return flag->load(); };
    monitor.progress = [guard](double fraction, double) {
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [guard, fraction] {
                if (guard) {
                    guard->m_progress->setValue(static_cast<int>(fraction * 1000));
                }
            },
            Qt::QueuedConnection);
    };
    runAsync(
        this,
        [path = m_source->text(), work, monitor]() -> decltype(work(std::declval<const IByteSource&>(), monitor)) {
            const auto source = FileSource::open(path);
            if (!source) {
                return std::unexpected(source.error());
            }
            return work(**source, monitor);
        },
        [this, done](auto result) {
            setBusy(false);
            if (!result) {
                setStatus(result.error().localized());
                return;
            }
            setStatus({});
            done(*result);
        });
}

void ForensicsPage::acquire()
{
    if (m_model.drives().isEmpty()) {
        setStatus(tr("No USB drive is connected"));
        return;
    }
    QStringList names;
    for (const auto& drive : m_model.drives()) {
        names << QString("%1 · %2 · %3").arg(drive.displayName(), formatSize(drive.disk.size), drive.disk.path);
    }
    bool accepted = false;
    const auto name = QInputDialog::getItem(this, tr("Create an image"), tr("Drive"), names, 0, false, &accepted);
    if (!accepted) {
        return;
    }
    const auto path = QFileDialog::getSaveFileName(this, tr("Copy the drive to an image"), "evidence.img",
                                                   tr("Disk images (*.img *.dd *.raw)"));
    if (path.isEmpty()) {
        return;
    }
    const auto drive = m_model.drives().at(names.indexOf(name));
    OperationDialog dialog(m_model, drive, AcquireRequest{path}, this);
    if (dialog.exec() == QDialog::Accepted) {
        setSource(path);
    }
}

QWidget* ForensicsPage::createVolumesTab()
{
    auto* tab = new QWidget;
    auto* layout = new QVBoxLayout(tab);
    layout->addWidget(mutedLabel(tr("Reads the partition tables and searches the headers of deleted partitions.")));
    auto* start = primaryButton(tr("Search for partitions"));
    start->setObjectName("findVolumes");
    layout->addWidget(buttonRow({start}));
    m_volumeList = createTable("foundVolumes", {tr("Position"), tr("Size"), tr("Content"), tr("Name"), tr("State")});
    layout->addWidget(m_volumeList, 1);
    connect(start, &QPushButton::clicked, this, [this] {
        analyze([](const IByteSource& source,
                   const IoMonitor&) -> Result<QList<FoundVolume>> { return findVolumes(source); },
                [this](const QList<FoundVolume>& volumes) {
                    m_volumes = volumes;
                    m_volumeList->clear();
                    for (const auto& volume : volumes) {
                        new QTreeWidgetItem(
                            m_volumeList, {QString::number(volume.offset), formatSize(volume.size),
                                           volume.filesystem.isEmpty() ? tr("not recognized") : volume.filesystem,
                                           printable(volume.label), volume.lost ? tr("lost partition") : tr("listed")});
                    }
                    setStatus(tr("%1 partitions").arg(volumes.size()));
                });
    });
    return tab;
}

QWidget* ForensicsPage::createCarvingTab()
{
    auto* tab = new QWidget;
    auto* layout = new QVBoxLayout(tab);
    layout->addWidget(
        mutedLabel(tr("Recognizes the files by their content, even when the file system is destroyed. The "
                      "names are lost, and a fragmented file is incomplete.")));
    m_types = new QLineEdit;
    m_types->setPlaceholderText(tr("Every type, or a list: %1").arg("jpg, pdf, docx"));
    m_types->setToolTip(FormatRegistry::instance().extensions().join(", "));
    m_types->setAccessibleName(tr("Types of files"));
    layout->addWidget(m_types);
    auto* start = primaryButton(tr("Recover to a directory…"));
    start->setObjectName("carve");
    layout->addWidget(buttonRow({start}));
    m_carved = createTable("carved", {tr("Position"), tr("Type"), tr("Size"), tr("State"), tr("File")});
    layout->addWidget(m_carved, 1);
    connect(start, &QPushButton::clicked, this, &ForensicsPage::carve);
    return tab;
}

void ForensicsPage::carve()
{
    CarveOptions options;
    options.outputDirectory = QFileDialog::getExistingDirectory(this, tr("Directory for the recovered files"));
    if (options.outputDirectory.isEmpty()) {
        return;
    }
    for (const auto& type : m_types->text().split(u',', Qt::SkipEmptyParts)) {
        options.extensions << type.trimmed().toLower();
    }
    analyze(
        [options](const IByteSource& source, const IoMonitor& monitor) { return carveFiles(source, options, monitor); },
        [this](const QList<CarvedFile>& files) {
            m_carved->clear();
            for (const auto& file : files) {
                auto* item =
                    new QTreeWidgetItem(m_carved, {QString::number(file.offset), file.format, formatSize(file.size),
                                                   file.duplicate  ? tr("duplicate")
                                                   : file.complete ? tr("complete")
                                                                   : tr("incomplete"),
                                                   file.path});
                item->setToolTip(4, "SHA-256: " + file.sha256);
            }
            setStatus(tr("%1 files").arg(files.size()));
        });
}

QWidget* ForensicsPage::createDeletedTab()
{
    auto* tab = new QWidget;
    auto* layout = new QVBoxLayout(tab);
    layout->addWidget(mutedLabel(tr("Reads the deleted entries of the file system, with their names and their folders "
                                    "(The Sleuth Kit).")));
    auto* start = primaryButton(tr("Search for deleted files"));
    start->setObjectName("findDeleted");
    m_recover = new QPushButton(tr("Recover the selected files…"));
    m_recover->setObjectName("recoverDeleted");
    m_recover->setEnabled(false);
    layout->addWidget(buttonRow({start, m_recover}));
    m_deletedList = createTable("deletedFiles", {tr("File"), tr("State")});
    m_deletedList->setColumnWidth(0, 460);
    m_deletedList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(m_deletedList, 1);
    connect(start, &QPushButton::clicked, this, &ForensicsPage::listDeleted);
    connect(m_recover, &QPushButton::clicked, this, &ForensicsPage::recoverDeleted);
    connect(m_deletedList, &QTreeWidget::itemSelectionChanged, this,
            [this] { m_recover->setEnabled(!m_deletedList->selectedItems().isEmpty()); });
    return tab;
}

void ForensicsPage::listDeleted()
{
    analyze(
        [&runner = m_model.services().runner, path = m_source->text()](const IByteSource& source,
                                                                       const IoMonitor&) -> Result<QList<DeletedFile>> {
            const DeletedFileFinder finder(runner);
            if (!finder.isAvailable()) {
                return fail(ErrorCode::NotFound, {USK_TEXT("The program %1 is not installed."), {"sleuthkit"}});
            }
            QList<DeletedFile> all;
            std::optional<Error> problem;
            for (const auto& volume : findVolumes(source)) {
                if (auto files = finder.list(path, volume)) {
                    all << *files;
                } else {
                    problem = files.error();
                }
            }
            if (all.isEmpty() && problem) {
                return std::unexpected(*problem);
            }
            return all;
        },
        [this](const QList<DeletedFile>& files) {
            m_deleted = files;
            m_deletedList->clear();
            for (int i = 0; i < files.size(); ++i) {
                const auto& file = files[i];
                auto* item = new QTreeWidgetItem(m_deletedList,
                                                 {printable(file.path), file.isDirectory   ? tr("folder")
                                                                        : file.reallocated ? tr("probably overwritten")
                                                                                           : tr("deleted")});
                item->setData(0, Qt::UserRole, i);
                if (file.isDirectory) {
                    item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
                }
            }
            setStatus(tr("%1 deleted files or folders").arg(files.size()));
        });
}

void ForensicsPage::recoverDeleted()
{
    const auto directory = QFileDialog::getExistingDirectory(this, tr("Directory for the recovered files"));
    if (directory.isEmpty()) {
        return;
    }
    QList<DeletedFile> files;
    for (const auto* item : m_deletedList->selectedItems()) {
        files << m_deleted[item->data(0, Qt::UserRole).toInt()];
    }
    struct Outcome
    {
        int recovered{0};
        QStringList problems;
    };
    analyze(
        [&runner = m_model.services().runner, path = m_source->text(), files,
         directory](const IByteSource&, const IoMonitor& monitor) -> Result<Outcome> {
            const DeletedFileFinder finder(runner);
            Outcome outcome;
            for (int i = 0; i < files.size() && !monitor.cancelled(); ++i) {
                if (const auto saved = finder.recover(path, files[i], directory)) {
                    ++outcome.recovered;
                } else {
                    outcome.problems << files[i].path;
                }
                monitor.progress(static_cast<double>(i + 1) / static_cast<double>(files.size()), 0);
            }
            return outcome;
        },
        [this](const Outcome& outcome) {
            setStatus(outcome.problems.isEmpty() ? tr("%1 files recovered").arg(outcome.recovered)
                                                 : tr("%1 files recovered, failures: %2")
                                                       .arg(outcome.recovered)
                                                       .arg(printable(outcome.problems.join(", "))));
        });
}

QWidget* ForensicsPage::createSearchTab()
{
    auto* tab = new QWidget;
    auto* layout = new QVBoxLayout(tab);
    layout->addWidget(mutedLabel(tr("Searches the whole image, with the deleted data and the free space, in UTF-8 and "
                                    "in UTF-16.")));
    auto* row = new QHBoxLayout;
    m_pattern = new QLineEdit;
    m_pattern->setObjectName("pattern");
    m_pattern->setAccessibleName(tr("Text to search"));
    m_pattern->setPlaceholderText(tr("Text to search"));
    auto* preset = new CalmComboBox;
    preset->addItem(tr("Text"), QString());
    preset->addItem(tr("Regular expression"), "regex");
    preset->addItem(tr("Email addresses"), "email");
    preset->addItem(tr("Web addresses"), "url");
    preset->addItem(tr("IP addresses"), "ipv4");
    preset->addItem(tr("Bank accounts (IBAN)"), "iban");
    preset->addItem(tr("MAC addresses"), "mac");
    preset->setObjectName("preset");
    row->addWidget(preset);
    row->addWidget(m_pattern, 1);
    layout->addLayout(row);
    auto* start = primaryButton(tr("Search"));
    start->setObjectName("search");
    layout->addWidget(buttonRow({start}));
    m_matches = createTable("matches", {tr("Position"), tr("Text"), tr("Encoding")});
    m_matches->setColumnWidth(1, 420);
    m_matches->setToolTip(tr("Double-click a line to see the bytes around it."));
    layout->addWidget(m_matches, 1);
    connect(preset, &QComboBox::currentIndexChanged, this, [this, preset] {
        const auto id = preset->currentData().toString();
        m_pattern->setProperty("preset", id);
        m_pattern->setEnabled(id.isEmpty() || id == "regex");
    });
    connect(start, &QPushButton::clicked, this, &ForensicsPage::search);
    connect(m_pattern, &QLineEdit::returnPressed, this, &ForensicsPage::search);
    connect(m_matches, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem* item) { showBytes(item->text(0).toULongLong()); });
    return tab;
}

void ForensicsPage::search()
{
    const auto preset = m_pattern->property("preset").toString();
    SearchOptions options{m_pattern->text(), preset == "regex"};
    if (searchPresets().contains(preset)) {
        options.pattern = searchPresets()[preset];
        options.regularExpression = true;
    }
    analyze(
        [options](const IByteSource& source, const IoMonitor& monitor) { return searchText(source, options, monitor); },
        [this, maximum = options.maximumMatches](const QList<TextMatch>& matches) {
            m_matches->clear();
            for (const auto& match : matches) {
                new QTreeWidgetItem(m_matches, {QString::number(match.offset), printable(match.text),
                                                match.utf16 ? "UTF-16" : "UTF-8"});
            }
            setStatus(matches.size() >= maximum
                          ? tr("More than %1 results: only the first ones are displayed.").arg(maximum)
                          : tr("%1 results").arg(matches.size()));
        });
}

QWidget* ForensicsPage::createStructureTab()
{
    auto* tab = new QWidget;
    auto* layout = new QVBoxLayout(tab);
    layout->addWidget(mutedLabel(tr("Decodes a file field by field: dimensions, dates, camera, position, author, "
                                    "contents of an archive.")));
    auto* start = primaryButton(tr("Analyze"));
    start->setObjectName("analyze");
    layout->addWidget(buttonRow({start}));
    m_fields = createTable("fields", {tr("Field"), tr("Value"), tr("Position"), tr("Size")});
    m_fields->setRootIsDecorated(true);
    m_fields->setColumnWidth(0, 260);
    m_fields->setColumnWidth(1, 260);
    layout->addWidget(m_fields, 2);
    m_bytes = new QPlainTextEdit;
    m_bytes->setObjectName("bytes");
    m_bytes->setReadOnly(true);
    m_bytes->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_bytes->setAccessibleName(tr("Bytes"));
    QFont font("monospace");
    font.setStyleHint(QFont::Monospace);
    m_bytes->setFont(font);
    layout->addWidget(m_bytes, 1);
    connect(start, &QPushButton::clicked, this, &ForensicsPage::showStructure);
    connect(m_fields, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item != nullptr) {
            showBytes(item->text(2).toULongLong());
        }
    });
    return tab;
}

void ForensicsPage::showStructure()
{
    m_fields->clear();
    showBytes(0);
    analyze(
        [](const IByteSource& source, const IoMonitor&) -> Result<ParsedFile> {
            auto file = FormatRegistry::instance().parse(source);
            if (!file) {
                return fail(ErrorCode::Format, USK_TEXT("The format is not recognized."));
            }
            return *file;
        },
        [this](const ParsedFile& file) {
            const std::function<void(const Field&, QTreeWidgetItem*)> add = [&](const Field& field,
                                                                                QTreeWidgetItem* parent) {
                const QStringList texts{printable(field.name), printable(field.value), QString::number(field.offset),
                                        QString::number(field.size)};
                auto* item =
                    parent != nullptr ? new QTreeWidgetItem(parent, texts) : new QTreeWidgetItem(m_fields, texts);
                for (const auto& child : field.children) {
                    add(child, item);
                }
            };
            add(file.root, nullptr);
            m_fields->expandToDepth(2);
            setStatus(file.format);
        });
}

void ForensicsPage::showBytes(quint64 offset)
{
    const auto source = FileSource::open(m_source->text());
    if (!source) {
        setStatus(source.error().localized());
        return;
    }
    m_bytes->setPlainText(hexDump(**source, offset - offset % 16, 512));
    if (m_tabs->currentWidget() != m_bytes->parentWidget()) {
        m_tabs->setCurrentWidget(m_bytes->parentWidget());
    }
}

QWidget* ForensicsPage::createMapTab()
{
    auto* tab = new QWidget;
    auto* layout = new QVBoxLayout(tab);
    layout->addWidget(
        mutedLabel(tr("Shows the empty, readable, and encrypted or compressed areas. Also verifies an erasure.")));
    auto* start = primaryButton(tr("Measure"));
    start->setObjectName("map");
    layout->addWidget(buttonRow({start}));
    m_entropy = new EntropyView;
    layout->addWidget(m_entropy);
    m_mapText = textLabel({});
    m_mapText->setObjectName("mapText");
    layout->addWidget(m_mapText);
    layout->addStretch();
    connect(start, &QPushButton::clicked, this, &ForensicsPage::showMap);
    return tab;
}

void ForensicsPage::showMap()
{
    analyze([](const IByteSource& source, const IoMonitor& monitor) { return mapContent(source, 200, monitor); },
            [this](const ContentMap& map) {
                m_entropy->setValues(map.entropy);
                const auto percent = [](double value) { return QString::number(100 * value, 'f', 1); };
                m_mapText->setText(
                    tr("Empty: %1 % · Encrypted, compressed or random: %2 % · Readable: %3 %")
                        .arg(percent(map.empty), percent(map.random), percent(map.data)) +
                    "\n" + (map.looksErased() ? tr("No readable data was found.") : tr("The image contains data.")));
            });
}

} // namespace usk

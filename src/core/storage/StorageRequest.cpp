#include "core/storage/StorageRequest.h"

#include "core/common/Units.h"

#include <QJsonArray>
#include <QRegularExpression>

#include <algorithm>
#include <array>
#include <optional>

namespace usk {
namespace {

/// Two-way table between the values of an enumeration and their names in JSON.
template <typename E> using Names = QList<std::pair<E, QString>>;

const Names<PartitionTable>& tableNames()
{
    static const Names<PartitionTable> names{
        {PartitionTable::Gpt, "gpt"}, {PartitionTable::Mbr, "dos"}, {PartitionTable::None, "none"}};
    return names;
}
const Names<EraseMethod>& eraseNames()
{
    static const Names<EraseMethod> names{{EraseMethod::Quick, "quick"},
                                          {EraseMethod::Zero, "zero"},
                                          {EraseMethod::Random, "random"},
                                          {EraseMethod::Discard, "discard"}};
    return names;
}
const Names<EraseProfile>& profileNames()
{
    static const Names<EraseProfile> names{{EraseProfile::Clear, "clear"},
                                           {EraseProfile::Random, "random"},
                                           {EraseProfile::Dod, "dod"},
                                           {EraseProfile::Vsitr, "vsitr"},
                                           {EraseProfile::Maximum, "maximum"}};
    return names;
}
const Names<EncryptionOptions::Kind>& encryptionNames()
{
    using Kind = EncryptionOptions::Kind;
    static const Names<Kind> names{{Kind::None, "none"},
                                   {Kind::Luks2, "luks2"},
                                   {Kind::Luks1, "luks1"},
                                   {Kind::VeraCrypt, "veracrypt"},
                                   {Kind::BitLocker, "bitlocker"}};
    return names;
}
const Names<LuksKeyRequest::Action>& keyActionNames()
{
    using Action = LuksKeyRequest::Action;
    static const Names<Action> names{{Action::Add, "add"}, {Action::Change, "change"}, {Action::Remove, "remove"}};
    return names;
}

template <typename E> QString nameOf(const Names<E>& names, E value)
{
    const auto found = std::ranges::find(names, value, &std::pair<E, QString>::first);
    return found != names.end() ? found->second : QString();
}

/// Reads the values of a JSON object and remembers whether one of them was unknown. A value
/// that is not recognized must stop the request, not become a default.
class Reader
{
public:
    explicit Reader(QJsonObject object) : m_object(std::move(object)) {}

    [[nodiscard]] QString text(const char* key) const { return m_object[key].toString(); }
    [[nodiscard]] bool flag(const char* key) const { return m_object[key].toBool(); }
    [[nodiscard]] int number(const char* key) const { return m_object[key].toInt(); }
    [[nodiscard]] Secret secret(const char* key) const { return Secret(text(key)); }
    [[nodiscard]] QJsonObject object(const char* key) const { return m_object[key].toObject(); }
    [[nodiscard]] QJsonArray array(const char* key) const { return m_object[key].toArray(); }
    [[nodiscard]] quint64 size(const char* key)
    {
        bool valid = false;
        const auto value = text(key).toULongLong(&valid);
        m_valid = m_valid && valid;
        return value;
    }
    template <typename E> [[nodiscard]] E choice(const char* key, const Names<E>& names)
    {
        const auto found = std::ranges::find(names, text(key), &std::pair<E, QString>::second);
        if (found == names.end()) {
            m_valid = false;
            return E{};
        }
        return found->first;
    }
    void merge(const Reader& other) { m_valid = m_valid && other.m_valid; }
    [[nodiscard]] bool isValid() const { return m_valid; }

private:
    QJsonObject m_object;
    bool m_valid{true};
};

QString toText(const Secret& secret)
{
    return QString::fromUtf8(secret.reveal());
}

QJsonObject toJson(const EncryptionOptions& options)
{
    QJsonObject object{{"kind", nameOf(encryptionNames(), options.kind)}};
    if (options.isEnabled()) {
        object["cipher"] = options.cipher;
        object["keyBits"] = options.keyBits;
        object["derivation"] = options.derivation;
        object["iterationMs"] = options.iterationMs;
        object["passphrase"] = toText(options.passphrase);
        object["recoveryKey"] = toText(options.recoveryKey);
    }
    return object;
}

EncryptionOptions readEncryption(Reader& parent, const char* key)
{
    Reader reader(parent.object(key));
    EncryptionOptions options;
    options.kind = reader.choice("kind", encryptionNames());
    if (options.isEnabled()) {
        options.cipher = reader.text("cipher");
        options.keyBits = reader.number("keyBits");
        options.derivation = reader.text("derivation");
        options.iterationMs = reader.number("iterationMs");
        options.passphrase = reader.secret("passphrase");
        options.recoveryKey = reader.secret("recoveryKey");
    }
    parent.merge(reader);
    return options;
}

QJsonObject toJson(const PartitionSpec& spec)
{
    QJsonObject options;
    for (auto it = spec.options.cbegin(); it != spec.options.cend(); ++it) {
        options[it.key()] = it.value();
    }
    return {{"size", QString::number(spec.size)},
            {"filesystem", spec.filesystem},
            {"label", spec.label},
            {"options", options},
            {"bootable", spec.bootable},
            {"encryption", toJson(spec.encryption)}};
}

PartitionSpec readPartition(Reader& parent, const QJsonObject& object)
{
    Reader reader(object);
    PartitionSpec spec;
    spec.size = reader.size("size");
    spec.filesystem = reader.text("filesystem");
    spec.label = reader.text("label");
    spec.bootable = reader.flag("bootable");
    spec.encryption = readEncryption(reader, "encryption");
    const auto options = reader.object("options");
    for (auto it = options.begin(); it != options.end(); ++it) {
        spec.options[it.key()] = it.value().toString();
    }
    parent.merge(reader);
    return spec;
}

Status validateEncryption(const EncryptionOptions& options)
{
    if (!options.isEnabled()) {
        return {};
    }
    if (options.kind == EncryptionOptions::Kind::BitLocker) {
        return fail(ErrorCode::InvalidArgument,
                    USK_TEXT("Linux can open a BitLocker volume, but only Windows can create one. "
                             "Choose VeraCrypt to share the drive with Windows."));
    }
    const bool veraCrypt = options.kind == EncryptionOptions::Kind::VeraCrypt;
    if (veraCrypt && options.cipher != "aes-xts-plain64") {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("Invalid encryption options."));
    }
    const QStringList ciphers{"aes-xts-plain64", "serpent-xts-plain64", "twofish-xts-plain64"};
    const QStringList derivations{"argon2id", "argon2i", "pbkdf2"};
    if (!ciphers.contains(options.cipher) || !derivations.contains(options.derivation) ||
        (options.keyBits != 256 && options.keyBits != 512) || options.iterationMs < 100 ||
        options.iterationMs > 60'000) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("Invalid encryption options."));
    }
    // VeraCrypt limits the passphrase to 128 bytes, and cryptsetup to 512 characters.
    const int limit = veraCrypt ? 128 : 512;
    if (options.passphrase.size() < 8 || options.passphrase.size() > limit) {
        return fail(ErrorCode::InvalidArgument,
                    {USK_TEXT("The passphrase needs between 8 and %1 characters."), {QString::number(limit)}});
    }
    if (options.passphrase.reveal().contains('\n') || options.recoveryKey.reveal().contains('\n')) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("The passphrase cannot contain a line break."));
    }
    if (veraCrypt && !options.recoveryKey.isEmpty()) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("VeraCrypt volumes do not support a recovery key."));
    }
    return {};
}

Status validatePartition(const PartitionSpec& spec)
{
    USK_TRY(validateEncryption(spec.encryption));
    if (spec.filesystem == "none") {
        return {};
    }
    const auto* filesystem = FilesystemCatalog::find(spec.filesystem);
    if (filesystem == nullptr) {
        return fail(ErrorCode::InvalidArgument, {USK_TEXT("Unknown file system: %1"), {spec.filesystem}});
    }
    return FilesystemCatalog::validate(*filesystem, spec.label, spec.options, spec.size);
}

Status validateLayout(const LayoutRequest& layout)
{
    const auto count = layout.partitions.size();
    if (count == 0) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("Add at least one partition."));
    }
    if (layout.table == PartitionTable::None && count > 1) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("Several partitions need a partition table."));
    }
    if (layout.table == PartitionTable::Mbr && count > 4) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("An MBR table is limited to 4 partitions. Choose GPT."));
    }
    if (count > 32) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("There are too many partitions."));
    }
    for (qsizetype i = 0; i < count; ++i) {
        USK_TRY(validatePartition(layout.partitions[i]));
        const auto size = layout.partitions[i].size;
        if (size == 0 && i + 1 < count) {
            return fail(ErrorCode::InvalidArgument, USK_TEXT("Only the last partition can use the rest of the drive."));
        }
        if (size != 0 && size < MiB) {
            return fail(ErrorCode::InvalidArgument, USK_TEXT("A partition needs at least 1 MB."));
        }
    }
    return {};
}

Status validateImage(const QString& path, const QString& sha256)
{
    if (!path.startsWith(u'/')) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("The path of the file must be absolute."));
    }
    static const QRegularExpression pattern("^([0-9a-fA-F]{64})?$");
    if (!pattern.match(sha256).hasMatch()) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("A SHA-256 checksum has 64 hexadecimal characters."));
    }
    return {};
}

} // namespace

QList<ErasePass> passesOf(EraseProfile profile)
{
    constexpr ErasePass random{true, 0};
    const auto fixed = [](quint8 value) { return ErasePass{false, value}; };
    switch (profile) {
    case EraseProfile::Clear:
        return {fixed(0x00)};
    case EraseProfile::Random:
        return {random};
    case EraseProfile::Dod:
        return {fixed(0x00), fixed(0xff), random};
    case EraseProfile::Vsitr:
        return {fixed(0x00), fixed(0xff), fixed(0x00), fixed(0xff), fixed(0x00), fixed(0xff), fixed(0xaa)};
    case EraseProfile::Maximum:
        return {random, random, fixed(0x00)};
    }
    return {};
}

bool StorageRequest::isDestructive() const
{
    return !std::holds_alternative<AcquireRequest>(operation) && !std::holds_alternative<UnlockRequest>(operation) &&
           !std::holds_alternative<BenchmarkRequest>(operation);
}

Status StorageRequest::validate() const
{
    static const QRegularExpression node("^/dev/[a-zA-Z0-9]+$");
    if (!node.match(device.node).hasMatch() || device.size == 0) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("The drive is not valid."));
    }
    return std::visit(Overloaded{
                          [](const LayoutRequest& r) { return validateLayout(r); },
                          [](const FormatPartitionRequest& r) -> Status {
                              if (r.number < 1) {
                                  return fail(ErrorCode::InvalidArgument, USK_TEXT("Select a partition."));
                              }
                              return validatePartition(r.specification);
                          },
                          [](const AddPartitionRequest& r) { return validatePartition(r.specification); },
                          [](const DeletePartitionRequest& r) -> Status {
                              if (r.number < 1) {
                                  return fail(ErrorCode::InvalidArgument, USK_TEXT("Select a partition."));
                              }
                              return {};
                          },
                          [](const EraseRequest&) { return Status{}; },
                          [](const WipeFreeSpaceRequest&) { return Status{}; },
                          [](const UnlockRequest& r) -> Status {
                              if (r.passphrase.isEmpty()) {
                                  return fail(ErrorCode::InvalidArgument, USK_TEXT("Enter the passphrase."));
                              }
                              if (r.kind == EncryptionOptions::Kind::None) {
                                  return fail(ErrorCode::InvalidArgument, USK_TEXT("The request is not valid."));
                              }
                              return {};
                          },
                          [](const WriteImageRequest& r) { return validateImage(r.image, r.sha256); },
                          [](const LiveUsbRequest& r) -> Status {
                              USK_TRY(validateImage(r.image, r.sha256));
                              USK_TRY(FilesystemCatalog::validate(*FilesystemCatalog::find("vfat"), r.label, {}, 0));
                              if (r.label.isEmpty()) {
                                  return fail(ErrorCode::InvalidArgument, USK_TEXT("The drive needs a name."));
                              }
                              if (r.persistenceSize != 0 && r.persistenceSize < 256 * MiB) {
                                  return fail(ErrorCode::InvalidArgument,
                                              USK_TEXT("The persistent partition needs at least 256 MB."));
                              }
                              if (r.persistenceLabel != "persistence" && r.persistenceLabel != "casper-rw") {
                                  return fail(ErrorCode::InvalidArgument, USK_TEXT("The request is not valid."));
                              }
                              if (r.persistenceEncryption.kind == EncryptionOptions::Kind::VeraCrypt) {
                                  return fail(ErrorCode::InvalidArgument,
                                              USK_TEXT("A live system can only open a LUKS partition."));
                              }
                              return r.persistenceSize != 0 ? validateEncryption(r.persistenceEncryption) : Status{};
                          },
                          [](const AcquireRequest& r) { return validateImage(r.output, {}); },
                          [](const CapacityTestRequest&) { return Status{}; },
                          [](const BenchmarkRequest&) { return Status{}; },
                          [](const LuksKeyRequest& r) -> Status {
                              const bool needsNew = r.action != LuksKeyRequest::Action::Remove;
                              if (r.passphrase.isEmpty()) {
                                  return fail(ErrorCode::InvalidArgument, USK_TEXT("Enter the passphrase."));
                              }
                              if (needsNew && (r.newPassphrase.size() < 8 || r.newPassphrase.size() > 512)) {
                                  return fail(ErrorCode::InvalidArgument,
                                              {USK_TEXT("The passphrase needs between 8 and %1 characters."), {"512"}});
                              }
                              return {};
                          },
                      },
                      operation);
}

QJsonObject StorageRequest::toJson() const
{
    auto object = std::visit(
        Overloaded{
            [](const LayoutRequest& r) {
                QJsonArray partitions;
                for (const auto& partition : r.partitions) {
                    partitions << usk::toJson(partition);
                }
                return QJsonObject{{"operation", "layout"},
                                   {"table", nameOf(tableNames(), r.table)},
                                   {"erase", nameOf(eraseNames(), r.erase)},
                                   {"partitions", partitions}};
            },
            [](const FormatPartitionRequest& r) {
                return QJsonObject{{"operation", "format-partition"},
                                   {"number", r.number},
                                   {"specification", usk::toJson(r.specification)}};
            },
            [](const AddPartitionRequest& r) {
                return QJsonObject{{"operation", "add-partition"}, {"specification", usk::toJson(r.specification)}};
            },
            [](const DeletePartitionRequest& r) {
                return QJsonObject{{"operation", "delete-partition"}, {"number", r.number}};
            },
            [](const EraseRequest& r) {
                return QJsonObject{{"operation", "erase"},
                                   {"profile", nameOf(profileNames(), r.profile)},
                                   {"verify", r.verify},
                                   {"hardware", r.hardware}};
            },
            [](const WipeFreeSpaceRequest& r) {
                return QJsonObject{{"operation", "wipe-free-space"}, {"number", r.number}};
            },
            [](const UnlockRequest& r) {
                return QJsonObject{{"operation", "unlock"},
                                   {"number", r.number},
                                   {"kind", nameOf(encryptionNames(), r.kind)},
                                   {"passphrase", toText(r.passphrase)}};
            },
            [](const WriteImageRequest& r) {
                return QJsonObject{
                    {"operation", "write-image"}, {"image", r.image}, {"sha256", r.sha256}, {"verify", r.verify}};
            },
            [](const LiveUsbRequest& r) {
                return QJsonObject{{"operation", "live-usb"},
                                   {"image", r.image},
                                   {"sha256", r.sha256},
                                   {"label", r.label},
                                   {"legacyBoot", r.legacyBoot},
                                   {"persistenceSize", QString::number(r.persistenceSize)},
                                   {"persistenceLabel", r.persistenceLabel},
                                   {"persistenceEncryption", usk::toJson(r.persistenceEncryption)},
                                   {"dataPartition", r.dataPartition}};
            },
            [](const AcquireRequest& r) {
                return QJsonObject{{"operation", "acquire"}, {"output", r.output}};
            },
            [](const CapacityTestRequest& r) {
                return QJsonObject{{"operation", "capacity-test"}, {"complete", r.complete}};
            },
            [](const BenchmarkRequest&) {
                return QJsonObject{{"operation", "benchmark"}};
            },
            [](const LuksKeyRequest& r) {
                return QJsonObject{{"operation", "luks-key"},
                                   {"number", r.number},
                                   {"action", nameOf(keyActionNames(), r.action)},
                                   {"passphrase", toText(r.passphrase)},
                                   {"newPassphrase", toText(r.newPassphrase)}};
            },
        },
        operation);
    object["device"] = device.toJson();
    return object;
}

Result<StorageRequest> StorageRequest::fromJson(const QJsonObject& object)
{
    Reader reader(object);
    StorageRequest request{DeviceIdentity::fromJson(object["device"].toObject()), {}};
    const auto name = reader.text("operation");
    if (name == "layout") {
        LayoutRequest layout;
        layout.table = reader.choice("table", tableNames());
        layout.erase = reader.choice("erase", eraseNames());
        for (const auto& partition : reader.array("partitions")) {
            layout.partitions << readPartition(reader, partition.toObject());
        }
        request.operation = layout;
    } else if (name == "format-partition") {
        request.operation =
            FormatPartitionRequest{reader.number("number"), readPartition(reader, reader.object("specification"))};
    } else if (name == "add-partition") {
        request.operation = AddPartitionRequest{readPartition(reader, reader.object("specification"))};
    } else if (name == "delete-partition") {
        request.operation = DeletePartitionRequest{reader.number("number")};
    } else if (name == "erase") {
        request.operation =
            EraseRequest{reader.choice("profile", profileNames()), reader.flag("verify"), reader.flag("hardware")};
    } else if (name == "wipe-free-space") {
        request.operation = WipeFreeSpaceRequest{reader.number("number")};
    } else if (name == "unlock") {
        request.operation = UnlockRequest{reader.number("number"), reader.choice("kind", encryptionNames()),
                                          reader.secret("passphrase")};
    } else if (name == "write-image") {
        request.operation = WriteImageRequest{reader.text("image"), reader.text("sha256"), reader.flag("verify")};
    } else if (name == "live-usb") {
        LiveUsbRequest live;
        live.image = reader.text("image");
        live.sha256 = reader.text("sha256");
        live.label = reader.text("label");
        live.legacyBoot = reader.flag("legacyBoot");
        live.persistenceSize = reader.size("persistenceSize");
        live.persistenceLabel = reader.text("persistenceLabel");
        live.persistenceEncryption = readEncryption(reader, "persistenceEncryption");
        live.dataPartition = reader.flag("dataPartition");
        request.operation = live;
    } else if (name == "acquire") {
        request.operation = AcquireRequest{reader.text("output")};
    } else if (name == "capacity-test") {
        request.operation = CapacityTestRequest{reader.flag("complete")};
    } else if (name == "benchmark") {
        request.operation = BenchmarkRequest{};
    } else if (name == "luks-key") {
        request.operation = LuksKeyRequest{reader.number("number"), reader.choice("action", keyActionNames()),
                                           reader.secret("passphrase"), reader.secret("newPassphrase")};
    } else {
        return fail(ErrorCode::InvalidArgument, {USK_TEXT("Unknown operation: %1"), {name}});
    }
    if (!reader.isValid()) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("The request is not valid."));
    }
    USK_TRY(request.validate());
    return request;
}

} // namespace usk

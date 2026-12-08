#include "DropboxLinuxPlatform.hpp"

#ifdef __linux__

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <optional>
#include <sys/stat.h>
#include <unistd.h>

namespace one_drive {
namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr qint64 kConfigurationLimit = 1024 * 1024;
constexpr auto kHashBudget = std::chrono::milliseconds(2500);
constexpr qsizetype kHashBufferSize = 256 * 1024;
// An installed compatibility provider scores 90. Its availability should beat
// this installation detector; the native provider's installed bonus wins later.
constexpr int kConfiguredRootConfidence = 85;

class ReadHandle {
public:
  explicit ReadHandle(const fs::path &path)
      : descriptor_(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)) {}
  ReadHandle(const ReadHandle &) = delete;
  ReadHandle &operator=(const ReadHandle &) = delete;
  ~ReadHandle() {
    if (descriptor_ >= 0) close(descriptor_);
  }
  int get() const { return descriptor_; }

private:
  int descriptor_;
};

QJsonObject read_configuration(const fs::path &configuration) {
  const auto file_path = configuration.empty()
      ? QDir::home().filePath(QStringLiteral(".dropbox/info.json"))
      : path_to_qstring(configuration);
  QFile file(file_path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  const auto bytes = file.read(kConfigurationLimit + 1);
  if (bytes.size() > kConfigurationLimit || file.error() != QFileDevice::NoError) return {};
  return QJsonDocument::fromJson(bytes).object();
}

bool contains_path(const fs::path &root, const fs::path &path) {
  const auto match = std::mismatch(root.begin(), root.end(), path.begin(), path.end());
  return match.first == root.end();
}

std::optional<fs::path> configured_account_root(const QJsonValue &account) {
  const auto text = account.toObject().value(QStringLiteral("path")).toString();
  if (text.isEmpty() || text.contains(QChar::Null)) return std::nullopt;
  const auto configured = path_from_qstring(text);
  if (!configured.is_absolute()) return std::nullopt;
  std::error_code error;
  const auto root = fs::canonical(configured, error);
  if (error || root == root.root_path()) return std::nullopt;
  if (!fs::is_directory(root, error) || error) return std::nullopt;
  return root;
}

QString time_token(const timespec &time) {
  return QStringLiteral("%1.%2").arg(time.tv_sec).arg(time.tv_nsec);
}

PathInspection describe(const struct stat &metadata) {
  const bool regular = S_ISREG(metadata.st_mode);
  PathInspection result{
      .exists = true,
      .size_bytes = regular ? metadata.st_size : 0,
      .mtime = metadata.st_mtim.tv_sec};
  auto &state = result.state;
  if (!regular && !S_ISDIR(metadata.st_mode)) {
    state.move_blocked = true;
    state.message = QStringLiteral("Only local regular files and directories can be moved by this provider.");
    return result;
  }
  const auto id = QStringLiteral("%1:%2")
                      .arg(static_cast<quint64>(metadata.st_dev))
                      .arg(static_cast<quint64>(metadata.st_ino));
  state.stable_identity = QStringLiteral("onedrive:linux-fileid:%1").arg(id);
  const auto contents = QStringLiteral("%1:%2:%3").arg(id).arg(metadata.st_size)
                            .arg(time_token(metadata.st_mtim));
  // Dropbox adds sync attributes to newly imported directories. That changes
  // ctime without changing their identity or entries, so folder undo uses mtime.
  state.revision_suffix = regular
      ? QStringLiteral("linux-write-v1:%1:%2").arg(contents, time_token(metadata.st_ctim))
      : QStringLiteral("linux-directory-v1:%1").arg(contents);
  state.can_capture_content_revision = regular;
  return result;
}

bool read_metadata(int descriptor, struct stat &metadata) {
  return descriptor >= 0 && fstat(descriptor, &metadata) == 0 && S_ISREG(metadata.st_mode);
}

bool matches_expected(const PathInspection &inspection, const QString &identity, const QString &revision) {
  return (identity.isEmpty() || inspection.state.stable_identity == identity) &&
         (revision.isEmpty() || inspection.state.revision_suffix == revision);
}

QString hash_bytes(int descriptor, off_t remaining, Clock::time_point deadline) {
  QByteArray buffer(kHashBufferSize, Qt::Uninitialized);
  QCryptographicHash hash(QCryptographicHash::Sha256);
  while (remaining > 0) {
    if (Clock::now() >= deadline) return {};
    const auto count = static_cast<std::size_t>(std::min<off_t>(remaining, buffer.size()));
    const auto actual = read(descriptor, buffer.data(), count);
    if (actual < 0 && errno == EINTR) continue;
    if (actual <= 0) return {};
    hash.addData(buffer.constData(), actual);
    remaining -= actual;
  }
  return QStringLiteral("onedrive:sha256:") + QString::fromLatin1(hash.result().toHex());
}

QString content_revision(const fs::path &path, const QString &expected_identity,
                          const QString &expected_revision, Clock::time_point deadline) {
  const ReadHandle handle(path);
  struct stat before {}, after {};
  if (!read_metadata(handle.get(), before)) return {};
  const auto snapshot = describe(before);
  if (!matches_expected(snapshot, expected_identity, expected_revision)) return {};
  const auto revision = hash_bytes(handle.get(), before.st_size, deadline);
  if (revision.isEmpty() || !read_metadata(handle.get(), after) ||
      !matches_expected(describe(after), snapshot.state.stable_identity, snapshot.state.revision_suffix) ||
      !matches_expected(inspect_linux_sync_path(path), snapshot.state.stable_identity, snapshot.state.revision_suffix)) {
    return {};
  }
  return revision;
}

} // namespace

SyncRootDetection detect_linux_dropbox_root(const fs::path &path, const fs::path &configuration) {
  std::error_code error;
  const auto resolved_path = fs::canonical(path, error);
  if (error) return {};
  const auto accounts = read_configuration(configuration);
  for (auto account = accounts.begin(); account != accounts.end(); ++account) {
    const auto root = configured_account_root(account.value());
    if (root && contains_path(*root, resolved_path)) {
      return {.matched = true,
              .authoritative = true,
              .confidence = kConfiguredRootConfidence,
              .source = QStringLiteral("dropbox_info_json"),
              .provider_name = QStringLiteral("Dropbox"),
              .message = QStringLiteral("Detected Dropbox from its configured Linux sync root.")};
    }
  }
  return {};
}

PathInspection inspect_linux_sync_path(const fs::path &path) {
  struct stat metadata {};
  if (lstat(path.c_str(), &metadata) == 0) return describe(metadata);
  const std::error_code error(errno, std::generic_category());
  PathInspection result;
  if (error != std::errc::no_such_file_or_directory && error != std::errc::not_a_directory) {
    result.state.move_blocked = true;
    result.state.message = QStringLiteral("Cannot inspect local sync entry: %1")
                               .arg(QString::fromStdString(error.message()));
  }
  return result;
}

QString linux_content_revision(const fs::path &path, const QString &expected_identity,
                               const QString &expected_revision) {
  return content_revision(path, expected_identity, expected_revision, Clock::now() + kHashBudget);
}

bool linux_file_contents_match(const fs::path &source, const fs::path &copy) {
  const auto copied_revision = content_revision(copy, {}, {}, Clock::time_point::max());
  return !copied_revision.isEmpty() &&
         copied_revision == content_revision(source, {}, {}, Clock::time_point::max());
}

} // namespace one_drive

#endif

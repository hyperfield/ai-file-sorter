#include "UpdateInstaller.hpp"
#include "CurlTls.hpp"
#include "Utils.hpp"

#include <curl/curl.h>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <stdexcept>
#include <memory>
#include <string>
#include <utility>

namespace {

/** @brief State for one HTTP attempt. The cache is opened only after validating the response. */
struct InstallerTransfer {
    CURL* curl;
    QFile output;
    const UpdateInstaller::ProgressCallback& progress;
    const UpdateInstaller::CancelCheck& canceled;
    qint64 offset;
    qint64 expected_size{-1};
    bool invalid_range{false};
    QByteArray content_range;

    /** @brief Clear redirect or interim headers before accepting the final response. */
    static size_t read_header(char* buffer, size_t size, size_t count, void* user)
    {
        auto& transfer = *static_cast<InstallerTransfer*>(user);
        const auto length = size * count;
        const auto header = QByteArray::fromRawData(buffer, static_cast<qsizetype>(length));
        if (header.startsWith("HTTP/")) {
            transfer.content_range.clear();
        } else if (header.left(14).toLower() == "content-range:") {
            transfer.content_range += header.mid(14).trimmed();
        }
        return length;
    }

    /** @brief Require the exact requested suffix, including the final byte and total size. */
    bool validate_suffix()
    {
        static const QRegularExpression pattern(
            QStringLiteral(R"(^bytes ([0-9]+)-([0-9]+)/([0-9]+)$)"),
            QRegularExpression::CaseInsensitiveOption);
        const auto match = pattern.match(QString::fromLatin1(content_range));
        bool ok = false;
        const auto start = match.captured(1).toLongLong(&ok);
        if (!ok || start != offset) return false;
        const auto end = match.captured(2).toLongLong(&ok);
        if (!ok || end < start) return false;
        expected_size = match.captured(3).toLongLong(&ok);
        return ok && expected_size > end && end == expected_size - 1;
    }

    /** @brief Append a verified suffix or replace a partial when the server returns a full body. */
    bool open_response()
    {
        long status = 0;
        if (curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK) return false;
        if (status == 200) {
            offset = 0;
            return output.open(QIODevice::WriteOnly | QIODevice::Truncate);
        }
        if (status != 206 || !offset || !validate_suffix()) {
            invalid_range = (status == 206);
            return false;
        }
        curl_off_t length = -1;
        if (curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &length) == CURLE_OK
            && length >= 0 && length != expected_size - offset) {
            invalid_range = true;
            return false;
        }
        return output.open(QIODevice::ReadWrite | QIODevice::ExistingOnly)
            && output.size() == offset && output.seek(offset);
    }

    /** @brief Write exactly the bytes accepted for the selected response. */
    static size_t write_chunk(char* data, size_t size, size_t count, void* user)
    {
        auto& transfer = *static_cast<InstallerTransfer*>(user);
        auto& file = transfer.output;
        if (!file.isOpen() && !transfer.open_response()) return 0;
        const auto length = static_cast<qint64>(size * count);
        if (transfer.expected_size >= 0 && length > transfer.expected_size - file.pos()) {
            transfer.invalid_range = true;
            return 0;
        }
        return file.write(data, length) == length ? size * count : 0;
    }

    /** @brief Report progress for the whole file, including the verified range offset. */
    static int report_progress(void* user, curl_off_t total, curl_off_t received,
                               curl_off_t, curl_off_t)
    {
        auto& transfer = *static_cast<InstallerTransfer*>(user);
        if (transfer.canceled && transfer.canceled()) return 1;
        if (!transfer.progress || !transfer.output.isOpen()) return 0;

        const auto now = transfer.offset + received;
        const auto expected = total > 0 ? transfer.offset + total : 0;
        const double fraction = expected ? static_cast<double>(now) / expected : 0.0;
        std::string message = "Downloaded " + Utils::format_size(now);
        if (expected) message += " / " + Utils::format_size(expected);
        transfer.progress(fraction, message);
        return 0;
    }
};

/** @brief Download one HTTP response. Return false only when a clean retry is warranted. */
bool transfer_installer(const std::string& url, const std::filesystem::path& path,
                        qint64 offset, const UpdateInstaller::ProgressCallback& progress,
                        const UpdateInstaller::CancelCheck& canceled)
{
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) throw std::runtime_error("Failed to initialize cURL for installer download.");

    InstallerTransfer transfer{curl.get(), QFile(path), progress, canceled, offset};
    CurlTls::configure(curl.get());
    const auto range = std::to_string(offset) + "-";
    if (offset) curl_easy_setopt(curl.get(), CURLOPT_RANGE, range.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl.get(), CURLOPT_HEADERFUNCTION, &InstallerTransfer::read_header);
    curl_easy_setopt(curl.get(), CURLOPT_HEADERDATA, &transfer);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, &InstallerTransfer::write_chunk);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(curl.get(), CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl.get(), CURLOPT_XFERINFOFUNCTION, &InstallerTransfer::report_progress);
    curl_easy_setopt(curl.get(), CURLOPT_XFERINFODATA, &transfer);

    auto result = curl_easy_perform(curl.get());
    long status = 0;
    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);
    if (result == CURLE_ABORTED_BY_CALLBACK) throw UpdateInstaller::DownloadCanceledError();
    if (offset && (status == 416 || transfer.invalid_range)) return false;
    if (result != CURLE_OK) {
        throw std::runtime_error(std::string("Installer download failed: ") + curl_easy_strerror(result));
    }
    if (!transfer.output.isOpen() || !transfer.output.flush()
        || (transfer.expected_size >= 0 && transfer.output.size() != transfer.expected_size)) {
        throw std::runtime_error("The installer transfer was incomplete.");
    }
    return true;
}

} // namespace

/** @brief Resume a digest-specific partial file, restarting once for stale range responses. */
void UpdateInstaller::default_download(const std::string& url,
                                       const std::filesystem::path& destination_path,
                                       ProgressCallback progress_cb,
                                       CancelCheck cancel_check)
{
    const auto offset = QFileInfo(destination_path).size();
    if (!transfer_installer(url, destination_path, offset, progress_cb, cancel_check)) {
        if (cancel_check && cancel_check()) throw DownloadCanceledError();
        transfer_installer(url, destination_path, 0, progress_cb, cancel_check);
    }
}

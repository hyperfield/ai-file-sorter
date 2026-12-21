#include "PdfTextExtractor.hpp"

#include "Logger.hpp"
#include "PdfPageOcr.hpp"
#include "Utils.hpp"

#include <QByteArray>
#include <QElapsedTimer>
#include <QImage>
#include <QProcess>
#include <QStandardPaths>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <unordered_set>
#include <vector>

#if defined(AI_FILE_SORTER_USE_PDFIUM)
#include "fpdf_edit.h"
#include "fpdf_text.h"
#include "fpdfview.h"
#endif

namespace {
constexpr int kOcrDpi = 300;
constexpr int kMaxOcrDimension = 4096;
constexpr int kMaxOcrPages = 16;
constexpr int kPageOcrTimeoutMs = 60000;
constexpr int kDocumentOcrTimeoutMs = 180000;
constexpr int kMinimumEmbeddedTextCharacters = 64;
constexpr qsizetype kMaxPdfTextBytes = 200000;
constexpr int kPdfTextTimeoutMs = 15000;
constexpr int kProcessPollMs = 100;
constexpr int kProcessStartTimeoutMs = 5000;
constexpr qsizetype kMaxRasterBytes = static_cast<qsizetype>(kMaxOcrDimension) * kMaxOcrDimension + 1024;

void check_stopped(const std::function<bool()>& should_stop)
{
    if (should_stop && should_stop()) throw std::runtime_error("Document analysis cancelled.");
}

QString clean_text(QString text)
{
    text.remove(QChar::ReplacementCharacter);
    text.remove(QChar(u'\0'));
    return text.simplified();
}

qsizetype useful_characters(const QString& text)
{
    return std::count_if(text.begin(), text.end(), [](QChar character) {
        return character.isLetterOrNumber();
    });
}

bool append_page(std::string& result, const QString& text, std::size_t max_bytes)
{
    if (text.isEmpty()) return result.size() < max_bytes;
    const auto bytes = text.toUtf8();
    const std::size_t separator = result.empty() ? 0 : 1;
    if (max_bytes - result.size() <= separator) return false;
    const std::size_t available = max_bytes - result.size() - separator;
    auto take = std::min(available, static_cast<std::size_t>(bytes.size()));
    const bool complete = take == static_cast<std::size_t>(bytes.size());
    if (!complete) {
        // Keep the excerpt boundary on a complete UTF-8 code point.
        while (take > 0 && (static_cast<unsigned char>(bytes.at(static_cast<qsizetype>(take))) & 0xc0) == 0x80) --take;
    }
    if (take > 0) {
        if (separator) result.push_back(' ');
        result.append(bytes.constData(), take);
    }
    return complete && result.size() < max_bytes;
}

/** @brief Limits expensive raster recognition while allowing subsequent searchable pages. */
class OcrPageBudget {
public:
    bool can_recognize() const
    {
        return pages_ < kMaxOcrPages && (!timer_.isValid() || timer_.elapsed() < kDocumentOcrTimeoutMs);
    }

    QString recognize(const QString& embedded, const QImage& image, int dpi,
                      const std::function<bool()>& should_stop)
    {
        check_stopped(should_stop);
        if (!can_recognize()) return embedded;
        if (!timer_.isValid()) timer_.start();
        ++pages_;
        const auto timeout = std::min<qint64>(kPageOcrTimeoutMs,
            std::max<qint64>(1, kDocumentOcrTimeoutMs - timer_.elapsed()));
        const auto recognized = recognizer_.recognize(image, dpi, static_cast<int>(timeout), should_stop);
        if (!recognized) {
            ++failed_pages_;
            return embedded;
        }
        const auto text = clean_text(QString::fromStdString(*recognized));
        // A sparse digital header is still useful if the scan yields no better text.
        return useful_characters(text) > useful_characters(embedded) ? text : embedded;
    }

    void finish(const std::filesystem::path& path, const std::string& result) const
    {
        if (pages_ == 0) return;
        if (auto logger = Logger::get_logger("core_logger")) {
            logger->info("Ran local OCR on {} page(s) of '{}'", pages_, Utils::path_to_utf8(path.filename()));
            if (failed_pages_ != 0) {
                logger->warn("Could not recognize {} PDF page(s) of '{}'", failed_pages_, Utils::path_to_utf8(path.filename()));
            }
            if (!can_recognize()) {
                logger->info("PDF OCR page or time budget reached for '{}'", Utils::path_to_utf8(path.filename()));
            }
        }
        if (result.empty() && failed_pages_ != 0) {
            throw std::runtime_error("PDF OCR could not complete recognition of the scanned pages.");
        }
    }

private:
    PdfPageOcr recognizer_;
    QElapsedTimer timer_;
    int pages_ = 0;
    int failed_pages_ = 0;
};

#if defined(AI_FILE_SORTER_USE_PDFIUM)
constexpr int kPdfiumTextChunkChars = 4096;
constexpr int kMaxPdfiumTextLayerCharacters = 200000;

class PdfiumLibrary {
public:
    PdfiumLibrary() { FPDF_InitLibrary(); }
    ~PdfiumLibrary() { FPDF_DestroyLibrary(); }
    std::mutex mutex;
};

PdfiumLibrary& pdfium_library()
{
    static PdfiumLibrary library;
    return library;
}

using PdfDocument = std::unique_ptr<std::remove_pointer_t<FPDF_DOCUMENT>, decltype(&FPDF_CloseDocument)>;
using PdfPage = std::unique_ptr<std::remove_pointer_t<FPDF_PAGE>, decltype(&FPDF_ClosePage)>;
using PdfTextPage = std::unique_ptr<std::remove_pointer_t<FPDF_TEXTPAGE>, decltype(&FPDFText_ClosePage)>;
using PdfBitmap = std::unique_ptr<std::remove_pointer_t<FPDF_BITMAP>, decltype(&FPDFBitmap_Destroy)>;

QString embedded_page_text(FPDF_PAGE page, const std::function<bool()>& should_stop)
{
    const PdfTextPage text_page(FPDFText_LoadPage(page), FPDFText_ClosePage);
    if (!text_page) return {};
    const int total = std::min(FPDFText_CountChars(text_page.get()), kMaxPdfiumTextLayerCharacters);
    QString text;
    for (int offset = 0; offset < total;) {
        check_stopped(should_stop);
        const int count = std::min(kPdfiumTextChunkChars, total - offset);
        std::vector<unsigned short> buffer(static_cast<std::size_t>(count) + 1);
        const int extracted = FPDFText_GetText(text_page.get(), offset, count, buffer.data());
        if (extracted <= 0) break;
        text.append(QString::fromUtf16(reinterpret_cast<const char16_t*>(buffer.data()), extracted - 1));
        offset += count;
    }
    return clean_text(std::move(text));
}

bool needs_ocr(FPDF_PAGE page, const QString& embedded)
{
    const auto count = useful_characters(embedded);
    if (count >= kMinimumEmbeddedTextCharacters) return false;
    const int objects = FPDFPage_CountObjects(page);
    if (count == 0) return objects != 0;
    // A short, searchable title alone needs no OCR. Scans sometimes have only a
    // digital page number or header, so inspect pages with sparse text for images.
    for (int i = 0; i < objects; ++i) {
        const int type = FPDFPageObj_GetType(FPDFPage_GetObject(page, i));
        if (type == FPDF_PAGEOBJ_IMAGE || type == FPDF_PAGEOBJ_FORM) return true;
    }
    return false;
}

struct RenderedPage {
    QImage image;
    int dpi;
};

RenderedPage render_page(FPDF_PAGE page)
{
    const double width = FPDF_GetPageWidthF(page);
    const double height = FPDF_GetPageHeightF(page);
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0) return {};
    constexpr double kPdfPointsPerInch = 72.0;
    const double scale = std::min(kOcrDpi / kPdfPointsPerInch,
                                  kMaxOcrDimension / std::max(width, height));
    const int pixels_wide = std::clamp(static_cast<int>(std::ceil(width * scale)), 1, kMaxOcrDimension);
    const int pixels_high = std::clamp(static_cast<int>(std::ceil(height * scale)), 1, kMaxOcrDimension);
    QImage image(pixels_wide, pixels_high, QImage::Format_Grayscale8);
    if (image.isNull()) return {};
    const PdfBitmap bitmap(FPDFBitmap_CreateEx(image.width(), image.height(), FPDFBitmap_Gray,
        image.bits(), static_cast<int>(image.bytesPerLine())), FPDFBitmap_Destroy);
    if (!bitmap) return {};
    FPDFBitmap_FillRect(bitmap.get(), 0, 0, image.width(), image.height(), 0xffffffff);
    FPDF_RenderPageBitmap(bitmap.get(), page, 0, 0, image.width(), image.height(), 0, FPDF_ANNOT);
    return {std::move(image), std::max(1, static_cast<int>(std::round(scale * kPdfPointsPerInch)))};
}

std::optional<std::string> extract_with_pdfium(const std::filesystem::path& path, std::size_t max_bytes,
                                                const std::function<bool()>& should_stop)
{
    // PDFium APIs are not thread-safe. Close all handles before releasing the lock.
    const std::lock_guard lock(pdfium_library().mutex);
    check_stopped(should_stop);
    const PdfDocument document(FPDF_LoadDocument(Utils::path_to_utf8(path).c_str(), nullptr), FPDF_CloseDocument);
    if (!document) return std::nullopt;
    const int page_count = FPDF_GetPageCount(document.get());
    OcrPageBudget ocr;
    std::string result;
    for (int i = 0; i < page_count && result.size() < max_bytes; ++i) {
        check_stopped(should_stop);
        const PdfPage page(FPDF_LoadPage(document.get(), i), FPDF_ClosePage);
        if (!page) continue;
        auto text = embedded_page_text(page.get(), should_stop);
        if (ocr.can_recognize() && needs_ocr(page.get(), text)) {
            auto rendered = render_page(page.get());
            text = ocr.recognize(text, rendered.image, rendered.dpi, should_stop);
        }
        if (!append_page(result, text, max_bytes)) break;
    }
    ocr.finish(path, result);
    return result;
}
#endif

std::optional<QByteArray> read_process(const QString& program, const QStringList& arguments,
                                       int timeout_ms, qsizetype max_bytes, bool allow_prefix,
                                       const std::function<bool()>& should_stop)
{
    check_stopped(should_stop);
    QProcess process;
    process.start(program, arguments);
    if (!process.waitForStarted(kProcessStartTimeoutMs)) {
        throw std::runtime_error("Could not start PDF utility '" + program.toStdString() + "'.");
    }
    const auto kill = [&] {
        process.kill();
        process.waitForFinished(kProcessStartTimeoutMs);
    };
    QElapsedTimer timer;
    timer.start();
    QByteArray output;
    while (true) {
        if (should_stop && should_stop()) {
            kill();
            throw std::runtime_error("Document analysis cancelled.");
        }
        process.waitForReadyRead(kProcessPollMs);
        auto chunk = process.readAllStandardOutput();
        const auto remaining = max_bytes - output.size();
        if (chunk.size() > remaining) {
            kill();
            if (!allow_prefix) return std::nullopt;
            output.append(chunk.constData(), remaining);
            return output;
        }
        output.append(chunk);
        process.readAllStandardError();
        if (process.state() == QProcess::NotRunning) break;
        if (timer.elapsed() >= timeout_ms) {
            kill();
            throw std::runtime_error("PDF utility timed out: " + program.toStdString());
        }
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) return std::nullopt;
    return output;
}

std::unordered_set<int> poppler_image_pages(const QString& path, const std::function<bool()>& should_stop)
{
    const auto pdfimages = QStandardPaths::findExecutable(QStringLiteral("pdfimages"));
    if (pdfimages.isEmpty()) return {};
    const auto data = read_process(pdfimages, {QStringLiteral("-list"), path}, kPdfTextTimeoutMs,
                                   kMaxPdfTextBytes, true, should_stop);
    std::unordered_set<int> pages;
    if (!data) return pages;
    std::istringstream lines(data->toStdString());
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream row(line);
        int page = 0;
        if (row >> page; page > 0) pages.insert(page);
    }
    return pages;
}

bool needs_poppler_ocr(const QString& text, int page, const QString& path,
                       std::optional<std::unordered_set<int>>& image_pages,
                       const std::function<bool()>& should_stop)
{
    const auto count = useful_characters(text);
    if (count == 0) return true;
    if (count >= kMinimumEmbeddedTextCharacters) return false;
    if (!image_pages) image_pages = poppler_image_pages(path, should_stop);
    return image_pages->contains(page);
}

QImage render_with_poppler(const QString& path, int page, const std::function<bool()>& should_stop)
{
    const auto pdftoppm = QStandardPaths::findExecutable(QStringLiteral("pdftoppm"));
    if (pdftoppm.isEmpty()) throw std::runtime_error("PDF OCR requires the Poppler pdftoppm utility.");
    const auto number = QString::number(page);
    const auto data = read_process(pdftoppm, {QStringLiteral("-q"), QStringLiteral("-f"), number,
        QStringLiteral("-l"), number, QStringLiteral("-singlefile"), QStringLiteral("-gray"),
        QStringLiteral("-scale-to"), QString::number(kMaxOcrDimension), path},
        kPdfTextTimeoutMs, kMaxRasterBytes, false, should_stop);
    return data ? QImage::fromData(*data, "PGM") : QImage();
}

std::string extract_with_poppler(const std::filesystem::path& path, std::size_t max_bytes,
                                 const std::function<bool()>& should_stop, bool allow_ocr = true)
{
    const auto pdftotext = QStandardPaths::findExecutable(QStringLiteral("pdftotext"));
    if (pdftotext.isEmpty()) {
#if !defined(AI_FILE_SORTER_USE_PDFIUM)
        throw std::runtime_error("PDF text extraction requires the Poppler pdftotext utility.");
#else
        return {};
#endif
    }
    const auto filename = QString::fromStdString(Utils::path_to_utf8(path));
    const auto data = read_process(pdftotext, {QStringLiteral("-layout"), QStringLiteral("-enc"),
        QStringLiteral("UTF-8"), QStringLiteral("-q"), filename, QStringLiteral("-")},
        kPdfTextTimeoutMs, kMaxPdfTextBytes, true, should_stop);
    if (!data || data->isEmpty()) return {};
    // Poppler emits a form feed for every page, including image-only pages.
    auto pages = QString::fromUtf8(*data).split(QChar(u'\f'));
    if (pages.back().isEmpty() && data->endsWith('\f')) pages.removeLast();
    OcrPageBudget ocr;
    std::string result;
    std::optional<std::unordered_set<int>> image_pages;
    for (qsizetype i = 0; i < pages.size() && result.size() < max_bytes; ++i) {
        check_stopped(should_stop);
        auto text = clean_text(pages.at(i));
        const int page = static_cast<int>(i + 1);
        if (allow_ocr && ocr.can_recognize() && needs_poppler_ocr(text, page, filename, image_pages, should_stop)) {
            const auto image = render_with_poppler(filename, page, should_stop);
            text = ocr.recognize(text, image, kOcrDpi, should_stop);
        }
        if (!append_page(result, text, max_bytes)) break;
    }
    ocr.finish(path, result);
    return result;
}
} // namespace

std::string PdfTextExtractor::extract(const std::filesystem::path& path, std::size_t max_bytes,
                                      const std::function<bool()>& should_stop)
{
    if (max_bytes == 0) return {};
#if defined(AI_FILE_SORTER_USE_PDFIUM)
    if (auto text = extract_with_pdfium(path, max_bytes, should_stop)) {
        if (!text->empty()) return *text;
        // Retain the original text-extraction fallback without repeating OCR
        // on scanned pages that PDFium has already processed.
        return extract_with_poppler(path, max_bytes, should_stop, false);
    }
#endif
    return extract_with_poppler(path, max_bytes, should_stop);
}

std::string PdfTextExtractor::cache_identity()
{
    return "pdf-ocr-v1:" + PdfPageOcr::configuration_id();
}

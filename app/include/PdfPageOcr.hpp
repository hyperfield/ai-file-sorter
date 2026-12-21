#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>

class QImage;
namespace tesseract { class TessBaseAPI; }

/** @brief Local OCR session for rendered PDF pages, initialized on first use. */
class PdfPageOcr {
public:
    /** @brief Construct an OCR session without loading language data. */
    PdfPageOcr();
    /** @brief Release the recognition engine and its language data. */
    ~PdfPageOcr();

    /**
     * @brief Recognize the UTF-8 text in a rendered grayscale page.
     * @param image Page image at the supplied resolution.
     * @param dpi Rendering resolution in pixels per inch.
     * @param timeout_ms Cooperative recognition deadline in milliseconds.
     * @param should_stop Optional cancellation check.
     * @return Recognized text (possibly empty), or nullopt for a failed recognition attempt.
     * @throws std::runtime_error If OCR initialization fails or analysis is cancelled.
     */
    std::optional<std::string> recognize(const QImage& image, int dpi, int timeout_ms,
                                         const std::function<bool()>& should_stop);

    /** @brief Identity of the selected OCR configuration for document evidence caching. */
    static std::string configuration_id();

private:
    std::unique_ptr<tesseract::TessBaseAPI> engine_;
};

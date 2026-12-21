#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>

/** @brief Extracts text from searchable and scanned PDFs without modifying the source. */
class PdfTextExtractor {
public:
    /**
     * @brief Prefer embedded page text and run local OCR when the text layer is absent or sparse.
     * @param path Native source PDF path.
     * @param max_bytes Maximum useful UTF-8 bytes to return.
     * @param should_stop Optional cooperative cancellation check.
     * @return Bounded document text in page order, or empty when no text can be extracted.
     */
    static std::string extract(const std::filesystem::path& path, std::size_t max_bytes,
                               const std::function<bool()>& should_stop);

    /** @brief PDF extraction and OCR identity for invalidating stale cached evidence. */
    static std::string cache_identity();
};

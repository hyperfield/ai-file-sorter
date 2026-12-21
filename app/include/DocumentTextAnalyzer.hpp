#pragma once

#include "FilenameWordLimits.hpp"
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

class ILLMClient;

inline constexpr std::size_t kDefaultDocumentAnalyzerMaxCharacters = 8000;
inline constexpr std::size_t kDefaultDocumentAnalyzerMaxFilenameWords = kDefaultFilenameWords;
inline constexpr std::size_t kDefaultDocumentAnalyzerMaxFilenameLength = 50;
inline constexpr int kDefaultDocumentAnalyzerMaxTokens = 256;

struct DocumentAnalysisResult {
    /**
     * @brief Short summary extracted from the document text.
     */
    std::string summary;
    /**
     * @brief Suggested filename based on the analyzed content (including extension).
     */
    std::string suggested_name;
    /** @brief Completion attempts, including intermediate summaries and budget rejections. */
    std::size_t summary_requests{0};
    /** @brief Number of source chunks summarized (one for an unsplit document). */
    std::size_t summarized_chunks{0};
    /** @brief True when bounded extractive evidence was needed instead of a model summary. */
    bool used_extractive_fallback{false};
};

/**
 * @brief Extracts document text and produces LLM-based summaries and rename suggestions.
 */
class DocumentTextAnalyzer {
public:
    /**
     * @brief Tuning knobs for document excerpting and filename cleanup.
     */
    struct Settings {
        /**
         * @brief Maximum useful UTF-8 text bytes to extract and summarize across all chunks.
         */
        size_t max_characters = kDefaultDocumentAnalyzerMaxCharacters;
        /**
         * @brief Maximum number of words to keep in the suggested filename.
         */
        size_t max_filename_words = kDefaultDocumentAnalyzerMaxFilenameWords;
        /**
         * @brief Maximum length of the suggested filename stem.
         */
        size_t max_filename_length = kDefaultDocumentAnalyzerMaxFilenameLength;
        /**
         * @brief Maximum number of tokens to generate for the response.
         */
        int max_tokens = kDefaultDocumentAnalyzerMaxTokens;
        /** @brief Optional cooperative cancellation check between extraction/chunk steps. */
        std::function<bool()> should_stop;
    };

    /**
     * @brief Construct with default settings.
     */
    DocumentTextAnalyzer();
    /**
     * @brief Construct with custom settings.
     */
    explicit DocumentTextAnalyzer(Settings settings);

    /**
     * @brief Analyze the document and return a summary + suggested filename.
     * @param document_path Path to the document to analyze.
     * @param llm LLM client used to generate the summary and filename.
     * @return Analysis result containing summary and suggested filename.
     */
    DocumentAnalysisResult analyze(const std::filesystem::path& document_path,
                                   ILLMClient& llm) const;

    /**
     * @brief Returns true if the file extension is supported for document analysis.
     * @param path Document path to inspect.
     * @return True when the document extension is supported.
     */
    static bool is_supported_document(const std::filesystem::path& path);
    /**
     * @brief Extraction-specific suffix for content evidence cache identities.
     * @param path Document whose extraction policy is being fingerprinted.
     * @return OCR-aware suffix for PDFs, or an empty string for other document formats.
     */
    static std::string extraction_cache_suffix(const std::filesystem::path& path);
    /**
     * @brief Attempts to read a creation date from supported document metadata.
     * @param path Document path to inspect.
     * @return Creation date formatted as YYYY-MM when available.
     */
    static std::optional<std::string> extract_creation_date(const std::filesystem::path& path);

private:
    std::string extract_text(const std::filesystem::path& path) const;
    std::string build_prompt(const std::string& excerpt,
                             const std::string& file_name, bool merging = false) const;
    std::string sanitize_filename(const std::string& value,
                                  size_t max_words,
                                  size_t max_length) const;

    static std::string normalize_filename(const std::string& base,
                                          const std::filesystem::path& original_path);
    static std::string trim(std::string value);
    static std::string slugify(const std::string& value);

    Settings settings_;
};

#pragma once
#include "AnalysisRun.hpp"
#include "ContentAnalysisCache.hpp"
#include "DocumentTextAnalyzer.hpp"
#include "ILLMClient.hpp"

namespace analysis_detail {
/**
 * @brief Manages a document analyzer and lazy language client for one document batch.
 */
class DocumentStage {
public:
    /**
     * @brief Borrow state for the duration of this stage.
     * @param state Active analysis run.
     */
    explicit DocumentStage(Run& state);
    /**
     * @brief Consume document evidence and create a model client only on a cache miss.
     */
    void process();

private:
    Run& run;
    AnalysisWorkflowContext& app_;
    std::unique_ptr<ILLMClient> llm;
    std::unique_ptr<DocumentTextAnalyzer> doc_analyzer;
    /**
     * @brief Resolve the document cache outcome and advance progress.
     * @param entry Source file.
     * @param already_renamed Suppress another rename.
     */
    void process_entry(const FileEntry& entry, bool already_renamed);
    /**
     * @brief Read the document date when enabled.
     * @param entry Source file.
     */
    void cache_date(const FileEntry& entry);
    /**
     * @brief Restore filename-based input unless a previous category must be retained.
     * @param entry Source file.
     * @param reason Extraction error.
     * @param already_renamed Suppress another rename.
     * @param log_failure Report a new failure.
     * @param document_only Existing cached category.
     */
    void handle_document_failure(const FileEntry& entry, const std::string& reason, bool already_renamed,
                                 bool log_failure, bool document_only);
    /**
     * @brief Build a document prompt from cached evidence.
     * @param entry Source file.
     * @param cached_analysis Recorded suggestion and summary.
     * @param already_renamed Suppress another rename.
     * @param document_only Existing cached category.
     */
    void reuse_evidence(const FileEntry& entry, const ContentAnalysisCache::Evidence& cached_analysis,
                        bool already_renamed, bool document_only);
    /**
     * @brief Extract and summarize a new document before publishing its name.
     * @param entry Source file.
     * @param evidence_key File version captured before inference.
     * @param already_renamed Suppress another rename.
     * @param document_only Existing cached category.
     */
    void analyze(const FileEntry& entry, const std::optional<ContentAnalysisCache::Key>& evidence_key,
                 bool already_renamed, bool document_only);
};
}  // namespace analysis_detail

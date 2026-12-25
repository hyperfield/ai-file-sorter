#pragma once
#include "AnalysisRun.hpp"
#include "ContentAnalysisCache.hpp"
#include "ImageAnalyzerFactory.hpp"
#include "VisualLlmRuntime.hpp"

namespace analysis_detail {
/**
 * @brief Consumes visual evidence before acquiring a backend and owns its CPU retry lifetime.
 */
class ImageStage {
public:
    /**
     * @brief Borrow state for the duration of this stage.
     * @param state Active analysis run.
     */
    explicit ImageStage(Run& state);
    /**
     * @brief Analyze queued images and release the backend before document and sorting stages.
     */
    void process();

private:
    Run& run;
    AnalysisWorkflowContext& app_;

    std::optional<VisualLlmRuntime::Backend> visual_backend;
    ImageAnalyzerSettings vision_settings;
    std::unique_ptr<ImageAnalyzer> analyzer;
    bool allow_visual_cpu_fallback = false;
    bool visual_runtime_summary_emitted = false;
    std::optional<bool> visual_cpu_fallback_choice;
    std::string skip_visual_reason;
    std::unordered_set<std::string> rejected_image_entries;
    /**
     * @brief Apply enabled date and place prefixes to an image name.
     * @param entry Source file.
     * @param raw_suggested_name Backend filename.
     * @return Enriched filename.
     */
    std::string enrich_image_suggestion(const FileEntry& entry, const std::string& raw_suggested_name);
    /**
     * @brief Remember a capture date independently of online place lookup.
     * @param entry Source file.
     */
    void cache_image_date(const FileEntry& entry);
    /**
     * @brief Consume both recorded success and unavailability before resolving a model.
     */
    void consume_cache();
    /**
     * @brief Restore a recorded filename fallback without decoding the file.
     * @param entry Source file.
     * @param already_renamed Whether to suppress a new suggestion.
     */
    void reuse_unavailable(const FileEntry& entry, bool already_renamed);
    /**
     * @brief Reuse a complete cached description and queue any required routing.
     * @param entry Source file.
     * @param evidence Stored visual description and name.
     * @param already_renamed Whether to suppress a new suggestion.
     */
    void reuse_evidence(const FileEntry& entry, const ContentAnalysisCache::Evidence& evidence, bool already_renamed);
    /**
     * @brief Resolve local or API vision settings and wire cancellation and progress.
     */
    void configure_backend();
    /**
     * @brief Report measured timing and emit one runtime summary per backend session.
     * @param entry Source file.
     * @param analysis Backend result containing timing data.
     */
    void emit_visual_diagnostics(const FileEntry& entry, const ImageAnalysisResult& analysis);
    /**
     * @brief Protect stale categories and reject invalid images before filename fallback.
     * @param entry Source file.
     * @param reason Diagnostic from the analyzer.
     * @param already_renamed Suppress another rename.
     * @param log_failure Report the error to the host.
     * @param visual_only Whether a cached row exists.
     */
    void handle_visual_failure(const FileEntry& entry, const std::string& reason, bool already_renamed,
                               bool log_failure, bool visual_only);
    /**
     * @brief Request host consent to use filename-only analysis.
     * @param reason Analyzer initialization error.
     */
    void confirm_visual_filename_fallback(const std::string& reason);
    /**
     * @brief Ask for CPU fallback once and configure the retry.
     * @param ex Failure that prompted fallback.
     */
    void switch_to_cpu(const std::exception& ex);
    /**
     * @brief Decide whether this failure qualifies for the single CPU retry.
     * @param ex Backend failure.
     * @return True if the GPU can be replaced by CPU inference.
     */
    bool can_retry(const std::exception& ex) const;
    /**
     * @brief Initialize vision once, then request filename fallback if initialization fails.
     */
    void initialize();
    /**
     * @brief Request consent and report why vision is unavailable.
     */
    void use_filenames();
    /**
     * @brief Process one image, retrying only on a qualifying GPU failure.
     * @param entry Source file.
     */
    void process_image(const FileEntry& entry);
    /**
     * @brief Analyze pixels and persist evidence before advancing progress.
     * @param entry Source file.
     * @param evidence_key File version captured before inference.
     * @param already_renamed Suppress a repeat rename.
     * @param visual_only Existing category with missing evidence or name.
     */
    void analyze(const FileEntry& entry, const std::optional<ContentAnalysisCache::Key>& evidence_key,
                 bool already_renamed, bool visual_only);
    /**
     * @brief Propagate cancellation and cache only definitive source failures.
     * @param ex Inference failure.
     * @param evidence_key File version captured before inference.
     */
    void record_failure(const std::exception& ex, const std::optional<ContentAnalysisCache::Key>& evidence_key);
    /**
     * @brief Recreate the backend on CPU and fall back to filenames on initialization failure.
     * @param entry Source file.
     * @param ex Retryable failure.
     * @param already_renamed Suppress another rename.
     * @param visual_only Whether to update a cached row.
     * @return True to retry the same image.
     */
    bool retry_on_cpu(const FileEntry& entry, const std::exception& ex, bool already_renamed, bool visual_only);
};
}  // namespace analysis_detail

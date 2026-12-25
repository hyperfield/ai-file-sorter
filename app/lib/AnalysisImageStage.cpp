#include "AnalysisImageStage.hpp"

#include <spdlog/logger.h>

#include <QObject>
#include <QString>
#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <utility>

#include "AnalysisCoordinator.hpp"
#include "ChatCompletionTransport.hpp"
#include "ContentAnalysisUnavailable.hpp"
#include "DatabaseManager.hpp"
#include "ImageAnalyzerFactory.hpp"
#include "ImageDecodeUtils.hpp"
#include "LlavaImageAnalyzer.hpp"
#include "Logger.hpp"
#include "Settings.hpp"
#include "TextEncoding.hpp"
#include "Utils.hpp"
#include "VisualLlmRuntime.hpp"

namespace analysis_detail {
namespace {
/**
 * @brief Format elapsed visual inference time for the host.
 * @param milliseconds Elapsed milliseconds.
 * @return Localized duration.
 */
QString format_timing_value(double milliseconds) {
    if (milliseconds >= 1000.0) {
        return QObject::tr("%1 s").arg(milliseconds / 1000.0, 0, 'f', 2);
    }
    if (milliseconds >= 100.0) {
        return QObject::tr("%1 ms").arg(milliseconds, 0, 'f', 0);
    }
    return QObject::tr("%1 ms").arg(milliseconds, 0, 'f', 1);
}

/**
 * @brief Describe the active inference device.
 * @param enabled GPU acceleration flag.
 * @return Device label.
 */
QString format_compute_mode(bool enabled) {
    return enabled ? QStringLiteral("GPU") : QStringLiteral("CPU");
}

/**
 * @brief Summarize timing for a single vision inference pass.
 * @param diagnostics Recorded phase timings.
 * @return Timing and batch summary.
 */
QString summarize_inference_pass(const ImageInferenceDiagnostics& diagnostics) {
    QString summary = QObject::tr("%1 total").arg(format_timing_value(diagnostics.total_ms));
    summary += QObject::tr(" (tokenize %1, eval %2, gen %3)")
                   .arg(format_timing_value(diagnostics.tokenize_ms), format_timing_value(diagnostics.eval_ms),
                        format_timing_value(diagnostics.generate_ms));
    if (diagnostics.used_image && diagnostics.image_batch_total > 0) {
        summary += QObject::tr(", image batches %1/%2")
                       .arg(diagnostics.image_batch_current)
                       .arg(diagnostics.image_batch_total);
    }
    return summary;
}
}  // namespace
ImageStage::ImageStage(Run& state) : run(state), app_(state.app_) {}

void ImageStage::process() {
    run.images.for_llm.reserve(run.images.entries.size());

    run.images.analyzed.reserve(run.images.entries.size());
    if (run.add_image_date_place_prefixes || run.add_image_date_to_category) {
        run.image_metadata_service = std::make_unique<ImageRenameMetadataService>(
            app_.settings.get_config_dir(),
            ImageRenameMetadataService::Options{.allow_online_place_lookup = run.add_image_date_place_prefixes});
    }
    consume_cache();
    if (run.analyze_images && !run.images.entries.empty()) {
        configure_backend();
        initialize();
        for (const auto& entry : run.images.entries) {
            if (run.update_stop())
                break;
            process_image(entry);
        }
        if (analyzer) {
            if (app_.core_logger) {
                app_.core_logger->info("Releasing visual analyzer before downstream LLM stages to free resources.");
            }
            analyzer.reset();
        }
    }
    std::erase_if(run.images.analyzed,
                  [this](const auto& entry) { return rejected_image_entries.contains(run.entry_key(entry)); });
}

std::string ImageStage::enrich_image_suggestion(const FileEntry& entry, const std::string& raw_suggested_name) {
    if (!run.add_image_date_place_prefixes) {
        return raw_suggested_name;
    }
    return run.image_metadata_service->enrich_suggested_name(Utils::utf8_to_path(entry.full_path), raw_suggested_name);
}

void ImageStage::cache_image_date(const FileEntry& entry) {
    if (!run.add_image_date_to_category || !run.image_metadata_service) {
        return;
    }
    const std::string key = run.entry_key(entry);
    if (run.images.dates.contains(key)) {
        return;
    }
    if (const auto date = run.image_metadata_service->extract_capture_date(Utils::utf8_to_path(entry.full_path))) {
        run.images.dates.emplace(key, *date);
    }
}

void ImageStage::consume_cache() {
    // Consume recorded outcomes before initializing a visual backend.
    std::vector<FileEntry> uncached_images;
    for (const auto& entry : run.images.entries) {
        if (run.update_stop()) {
            break;
        }
        const bool already_renamed = run.renamed_files.contains(run.entry_key(entry));
        if (already_renamed && run.rename_images_only) {
            continue;
        }
        const auto key = ContentAnalysisCache::make_key(Utils::utf8_to_path(entry.full_path),
                                                        content_analyzer_id(app_.settings, true));
        const auto evidence = key ? app_.db_manager.content_analysis_cache().find(*key) : std::nullopt;
        if (evidence) {
            reuse_evidence(entry, *evidence, already_renamed);
        } else if (key && app_.db_manager.content_analysis_cache().find_unavailable(*key)) {
            reuse_unavailable(entry, already_renamed);
        } else {
            uncached_images.push_back(entry);
        }
    }
    run.images.entries = std::move(uncached_images);
}

void ImageStage::reuse_unavailable(const FileEntry& entry, bool already_renamed) {
    const auto suggested = already_renamed ? std::string() : enrich_image_suggestion(entry, entry.file_name);
    run.images.info.emplace(run.entry_key(entry),
                            ContentInfo{suggested, std::nullopt, entry.file_name, entry.full_path, false});
    run.images.analyzed.push_back(entry);
    cache_image_date(entry);
    const bool cached = run.images.cached_indices.contains(run.entry_key(entry));
    run.update_cached_suggestion(run.images.cached_indices, entry, suggested, true);
    if (run.rename_images_only)
        run.persist_progress(entry, suggested, true);
    else if (!cached)
        run.other_entries.push_back(entry);
    app_.mark_progress_stage_item_skipped(ProgressStageId::ImageAnalysis, entry);
}

void ImageStage::reuse_evidence(const FileEntry& entry, const ContentAnalysisCache::Evidence& evidence,
                                bool already_renamed) {
    app_.set_progress_active_stage(ProgressStageId::ImageAnalysis);
    app_.mark_progress_stage_item_in_progress(ProgressStageId::ImageAnalysis, entry);
    app_.append_progress(
        to_utf8(app_.tr("[VISION] Using cached suggestion for %1").arg(QString::fromStdString(entry.file_name))));
    run.images.analyzed.push_back(entry);
    cache_image_date(entry);
    const auto suggested = already_renamed ? std::string() : enrich_image_suggestion(entry, evidence.suggested_name);
    run.images.info.emplace(run.entry_key(entry),
                            ContentInfo{suggested, std::nullopt, evidence.suggested_name,
                                        AnalysisCoordinator::build_image_prompt_path(
                                            entry.full_path, evidence.suggested_name, evidence.description),
                                        !suggested.empty()});
    const bool visual_only = run.images.cached_indices.contains(run.entry_key(entry)) &&
                             !run.complete_content_refresh(entry, run.rename_images_only);
    if (visual_only)
        run.update_cached_suggestion(run.images.cached_indices, entry, suggested, true);
    if (run.rename_images_only) {
        run.persist_progress(entry, suggested, true);
    } else if (!visual_only) {
        run.persist_progress(entry, suggested, false);
        run.images.for_llm.push_back(entry);
    }
    app_.mark_progress_stage_item_completed(ProgressStageId::ImageAnalysis, entry);
}

void ImageStage::configure_backend() {
    if (run.images.has_work) {
        app_.set_progress_active_stage(ProgressStageId::ImageAnalysis);
    }
    std::string error;
    visual_backend =
        VisualLlmRuntime::resolve_active_backend(app_.settings.get_visual_model_id(), app_.settings.get_custom_llms(),
                                                 app_.settings.get_custom_api_endpoints(), &error);
    if (!visual_backend) {
        throw std::runtime_error(error);
    }
    if (app_.core_logger && visual_backend->descriptor) {
        app_.core_logger->info("Using visual backend '{}' ({})", visual_backend->descriptor->display_name,
                               visual_backend->descriptor->id);
    }

    vision_settings.max_filename_words = app_.settings.get_image_filename_words();
    vision_settings.use_gpu = VisualLlmRuntime::should_use_gpu();
    const auto visual_gpu_override = read_env_bool("AI_FILE_SORTER_VISUAL_USE_GPU");
    if (visual_gpu_override.has_value()) {
        vision_settings.use_gpu = *visual_gpu_override;
    }
    if (visual_backend->api_endpoint) {
        vision_settings.use_gpu = false;
        vision_settings.should_cancel = [this] { return app_.stop_analysis.load() || app_.should_abort_analysis(); };
    }
    vision_settings.batch_progress = [this](int current_batch, int total_batches) {
        if (total_batches <= 0 || current_batch <= 0) {
            return;
        }
        const double percent = (static_cast<double>(current_batch) / static_cast<double>(total_batches)) * 100.0;
        app_.append_progress(to_utf8(app_.tr("[VISION] Decoding image batch %1/%2 (%3%)")
                                         .arg(current_batch)
                                         .arg(total_batches)
                                         .arg(percent, 0, 'f', 2)));
    };
    vision_settings.log_visual_output = app_.should_log_prompts();

    allow_visual_cpu_fallback = vision_settings.use_gpu && !visual_gpu_override.has_value();
}

void ImageStage::emit_visual_diagnostics(const FileEntry& entry, const ImageAnalysisResult& analysis) {
    const auto& diagnostics = analysis.diagnostics;
    if (!diagnostics.available) {
        return;
    }

    const QString backend_name = visual_backend && visual_backend->descriptor
                                     ? QString::fromUtf8(visual_backend->descriptor->display_name)
                                     : app_.tr("Unknown");
    const QString text_mode = format_compute_mode(diagnostics.text_gpu_enabled);
    const QString mmproj_mode = format_compute_mode(diagnostics.mmproj_gpu_enabled);
    if (!visual_runtime_summary_emitted) {
        app_.append_progress(to_utf8(app_.tr("[VISION] Runtime: backend=%1 | text=%2 | mmproj=%3 | batch_size=%4")
                                         .arg(backend_name, text_mode, mmproj_mode)
                                         .arg(diagnostics.batch_size)));
        visual_runtime_summary_emitted = true;
    }

    const QString image_name = QString::fromStdString(entry.file_name);
    const QString description_summary = summarize_inference_pass(diagnostics.description_pass);
    const QString filename_summary = summarize_inference_pass(diagnostics.filename_pass);
    app_.append_progress(
        to_utf8(app_.tr("[VISION] Timing %1: load %2 | describe %3 | filename %4 | total %5")
                    .arg(image_name, format_timing_value(diagnostics.bitmap_load_ms), description_summary,
                         filename_summary, format_timing_value(diagnostics.total_ms))));

    if (app_.core_logger) {
        app_.core_logger->info(
            "Visual timing '{}' backend='{}' text={} mmproj={} batch_size={} "
            "bitmap_load_ms={:.1f} describe_ms={:.1f} describe_tokenize_ms={:.1f} "
            "describe_eval_ms={:.1f} describe_gen_ms={:.1f} describe_image_batches={}/{} "
            "filename_ms={:.1f} filename_tokenize_ms={:.1f} filename_eval_ms={:.1f} "
            "filename_gen_ms={:.1f} total_ms={:.1f}",
            entry.file_name, visual_backend && visual_backend->descriptor ? visual_backend->descriptor->id : "unknown",
            diagnostics.text_gpu_enabled ? "gpu" : "cpu", diagnostics.mmproj_gpu_enabled ? "gpu" : "cpu",
            diagnostics.batch_size, diagnostics.bitmap_load_ms, diagnostics.description_pass.total_ms,
            diagnostics.description_pass.tokenize_ms, diagnostics.description_pass.eval_ms,
            diagnostics.description_pass.generate_ms, diagnostics.description_pass.image_batch_current,
            diagnostics.description_pass.image_batch_total, diagnostics.filename_pass.total_ms,
            diagnostics.filename_pass.tokenize_ms, diagnostics.filename_pass.eval_ms,
            diagnostics.filename_pass.generate_ms, diagnostics.total_ms);
    }
}

void ImageStage::handle_visual_failure(const FileEntry& entry, const std::string& reason, bool already_renamed,
                                       bool log_failure, bool visual_only) {
    if (log_failure) {
        app_.append_progress(
            to_utf8(app_.tr("[VISION-ERROR] %1 (%2)")
                        .arg(QString::fromStdString(entry.file_name), QString::fromStdString(reason))));
    }
    if (visual_only && run.content_refresh_keys.contains(run.entry_key(entry)))
        return;
    if (ImageDecodeUtils::supports_content_validation(QString::fromStdString(entry.full_path)) &&
        ImageDecodeUtils::decode_image(QString::fromStdString(entry.full_path)).isNull()) {
        rejected_image_entries.insert(run.entry_key(entry));
        return;
    }
    if (!run.rename_images_only && !visual_only) {
        run.other_entries.push_back(entry);
    }
    const std::string suggested_name =
        already_renamed ? std::string() : enrich_image_suggestion(entry, entry.file_name);
    run.images.info.emplace(run.entry_key(entry),
                            ContentInfo{suggested_name, std::nullopt, entry.file_name, entry.full_path, false});
    if (run.rename_images_only) {
        run.persist_progress(entry, suggested_name, true);
    }
    if (visual_only) {
        run.update_cached_suggestion(run.images.cached_indices, entry, suggested_name);
    }
}

void ImageStage::confirm_visual_filename_fallback(const std::string& reason) {
    if (app_.prompt_continue_without_visual_analysis(reason)) {
        return;
    }
    throw AnalysisCancelled("Visual analysis continuation without image understanding declined.");
}

void ImageStage::switch_to_cpu(const std::exception& ex) {
    if (!visual_cpu_fallback_choice.has_value()) {
        visual_cpu_fallback_choice = app_.prompt_visual_cpu_fallback(ex.what());
    }
    if (!visual_cpu_fallback_choice.value()) {
        throw AnalysisCancelled("Visual CPU fallback declined.");
    }
    vision_settings.use_gpu = false;
}

bool ImageStage::can_retry(const std::exception& ex) const {
    return allow_visual_cpu_fallback && vision_settings.use_gpu &&
           VisualLlmRuntime::should_offer_cpu_fallback(ex.what());
}

void ImageStage::initialize() {
    try {
        analyzer = ImageAnalyzerFactory::create(*visual_backend, vision_settings);
    } catch (const std::exception& ex) {
        const bool retry_on_cpu = VisualLlmRuntime::should_offer_cpu_fallback(ex.what());
        if (app_.core_logger) {
            app_.core_logger->warn("Visual analyzer initialization failed (retryable_on_cpu={}): {}", retry_on_cpu,
                                   ex.what());
        }
        if (allow_visual_cpu_fallback && retry_on_cpu) {
            switch_to_cpu(ex);
            app_.append_progress(to_utf8(app_.tr("[VISION] Switching visual analysis to CPU.")));
            if (app_.core_logger) {
                app_.core_logger->warn("Retrying visual analyzer initialization on CPU after GPU failure: {}",
                                       ex.what());
            }
            try {
                analyzer = ImageAnalyzerFactory::create(*visual_backend, vision_settings);
                if (app_.core_logger) {
                    app_.core_logger->info("Visual analyzer CPU fallback initialized successfully.");
                }
            } catch (const std::exception& init_ex) {
                skip_visual_reason = init_ex.what();
                if (app_.core_logger) {
                    app_.core_logger->error("Visual analyzer CPU fallback initialization failed: {}", init_ex.what());
                }
            }
        } else {
            skip_visual_reason = ex.what();
            if (app_.core_logger) {
                app_.core_logger->warn("Visual analysis disabled after initialization failure.");
            }
        }
    }
    if (!analyzer)
        use_filenames();
}

void ImageStage::use_filenames() {
    confirm_visual_filename_fallback(skip_visual_reason);
    if (!skip_visual_reason.empty()) {
        if (app_.core_logger) {
            app_.core_logger->warn("Visual analysis disabled; falling back to filenames: {}", skip_visual_reason);
        }
        app_.append_progress(to_utf8(app_.tr("[VISION-ERROR] %1").arg(QString::fromStdString(skip_visual_reason))));
    }
    app_.append_progress(to_utf8(app_.tr("[VISION] Visual analysis disabled; falling back to filenames.")));
}

void ImageStage::process_image(const FileEntry& entry) {
    const bool already_renamed = run.renamed_files.contains(run.entry_key(entry));
    if (already_renamed && run.rename_images_only)
        return;
    const bool visual_only = run.images.cached_indices.contains(run.entry_key(entry));
    run.images.analyzed.push_back(entry);
    cache_image_date(entry);
    app_.mark_progress_stage_item_in_progress(ProgressStageId::ImageAnalysis, entry);
    if (!analyzer) {
        handle_visual_failure(entry, {}, already_renamed, false, visual_only);
        app_.mark_progress_stage_item_skipped(ProgressStageId::ImageAnalysis, entry);
        return;
    }
    const auto evidence_key =
        ContentAnalysisCache::make_key(Utils::utf8_to_path(entry.full_path), content_analyzer_id(app_.settings, true));
    while (true) {
        try {
            analyze(entry, evidence_key, already_renamed, visual_only);
            return;
        } catch (const std::exception& ex) {
            record_failure(ex, evidence_key);
            if (can_retry(ex)) {
                if (retry_on_cpu(entry, ex, already_renamed, visual_only))
                    continue;
                return;
            }
            if (app_.core_logger) {
                app_.core_logger->warn("Visual analysis failed for '{}': {}", entry.file_name, ex.what());
            }
            handle_visual_failure(entry, ex.what(), already_renamed, true, visual_only);
            app_.mark_progress_stage_item_skipped(ProgressStageId::ImageAnalysis, entry);
            return;
        }
    }
}

void ImageStage::analyze(const FileEntry& entry, const std::optional<ContentAnalysisCache::Key>& evidence_key,
                         bool already_renamed, bool visual_only) {
    app_.append_progress(to_utf8(app_.tr("[VISION] Analyzing %1").arg(QString::fromStdString(entry.file_name))));
    const auto analysis = analyzer->analyze(Utils::utf8_to_path(entry.full_path));
    if (analysis.suggested_name.empty() || analysis.description.empty()) {
        throw std::runtime_error("Incomplete image content analysis.");
    }
    emit_visual_diagnostics(entry, analysis);
    if (evidence_key) {
        app_.db_manager.content_analysis_cache().store(*evidence_key, {analysis.suggested_name, analysis.description});
    }
    const std::string prompt_name = analysis.suggested_name;
    const std::string enriched_name = enrich_image_suggestion(entry, prompt_name);
    const auto prompt_path =
        AnalysisCoordinator::build_image_prompt_path(entry.full_path, prompt_name, analysis.description);

    const std::string suggested_name = already_renamed ? std::string() : enriched_name;
    const bool refreshed = run.complete_content_refresh(entry, run.rename_images_only);
    if (!run.rename_images_only) {
        run.persist_progress(entry, suggested_name, false);
    }
    run.images.info.emplace(run.entry_key(entry), ContentInfo{suggested_name, std::nullopt, prompt_name, prompt_path,
                                                              !suggested_name.empty()});
    if (run.rename_images_only) {
        run.persist_progress(entry, suggested_name, true);
    }
    if (visual_only && !refreshed) {
        run.update_cached_suggestion(run.images.cached_indices, entry, suggested_name);
    }

    if (!run.rename_images_only && (!visual_only || refreshed)) {
        run.images.for_llm.push_back(entry);
    }
    app_.mark_progress_stage_item_completed(ProgressStageId::ImageAnalysis, entry);
}

void ImageStage::record_failure(const std::exception& ex,
                                const std::optional<ContentAnalysisCache::Key>& evidence_key) {
    if (dynamic_cast<const ChatCompletionCancelled*>(&ex)) {
        throw AnalysisCancelled(ex.what());
    }
    if (evidence_key && dynamic_cast<const ContentAnalysisUnavailable*>(&ex) && !app_.stop_analysis.load() &&
        !run.update_stop()) {
        app_.db_manager.content_analysis_cache().store_unavailable(*evidence_key, ex.what());
    }
}

bool ImageStage::retry_on_cpu(const FileEntry& entry, const std::exception& ex, bool already_renamed,
                              bool visual_only) {
    if (app_.core_logger) {
        app_.core_logger->warn("Visual analysis failed for '{}' with retryable GPU error: {}", entry.file_name,
                               ex.what());
    }
    switch_to_cpu(ex);
    app_.append_progress(to_utf8(app_.tr("[VISION] GPU memory issue detected. Switching to CPU.")));

    if (app_.core_logger) {
        app_.core_logger->warn("Retrying visual analysis on CPU for '{}'.", entry.file_name);
    }
    try {
        analyzer = ImageAnalyzerFactory::create(*visual_backend, vision_settings);
        if (app_.core_logger) {
            app_.core_logger->info("Visual analyzer CPU fallback initialized successfully; retrying '{}'.",
                                   entry.file_name);
        }
        return true;
    } catch (const std::exception& init_ex) {
        if (app_.core_logger) {
            app_.core_logger->error("Visual analyzer CPU fallback initialization failed for '{}': {}", entry.file_name,
                                    init_ex.what());
        }
        handle_visual_failure(entry, init_ex.what(), already_renamed, true, visual_only);
        app_.mark_progress_stage_item_skipped(ProgressStageId::ImageAnalysis, entry);
        confirm_visual_filename_fallback(init_ex.what());
        app_.append_progress(to_utf8(app_.tr("[VISION] Visual analysis disabled for remaining images.")));
        analyzer.reset();
        return false;
    }
}
}  // namespace analysis_detail

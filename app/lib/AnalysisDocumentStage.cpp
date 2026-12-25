#include "AnalysisDocumentStage.hpp"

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
#include "DocumentTextAnalyzer.hpp"
#include "ILLMClient.hpp"
#include "Logger.hpp"
#include "Settings.hpp"
#include "Utils.hpp"

namespace analysis_detail {
constexpr int kDefaultDocumentOutputTokens = 256;
DocumentStage::DocumentStage(Run& state) : run(state), app_(state.app_) {}

void DocumentStage::process() {
    if (!run.analyze_documents || run.documents.entries.empty()) {
        return;
    }
    if (run.documents.has_work) {
        app_.set_progress_active_stage(ProgressStageId::DocumentAnalysis);
    }
    DocumentTextAnalyzer::Settings doc_settings;
    doc_settings.max_filename_words = app_.settings.get_document_filename_words();
    doc_settings.max_tokens = kDefaultDocumentOutputTokens;
    doc_settings.should_stop = [this] { return app_.stop_analysis.load() || run.update_stop(); };
    doc_analyzer = std::make_unique<DocumentTextAnalyzer>(doc_settings);
    for (const auto& entry : run.documents.entries) {
        if (run.update_stop())
            break;
        const bool already_renamed = run.renamed_files.contains(run.entry_key(entry));
        if (already_renamed && run.rename_documents_only)
            continue;
        process_entry(entry, already_renamed);
    }
}

void DocumentStage::process_entry(const FileEntry& entry, bool already_renamed) {
    const bool document_only = run.documents.cached_indices.contains(run.entry_key(entry));
    const auto path = Utils::utf8_to_path(entry.full_path);
    const auto evidence_key = ContentAnalysisCache::make_key(path, content_analyzer_id(app_.settings, false, path));
    const auto cached_analysis =
        evidence_key ? app_.db_manager.content_analysis_cache().find(*evidence_key) : std::nullopt;
    cache_date(entry);
    run.documents.analyzed.push_back(entry);
    app_.mark_progress_stage_item_in_progress(ProgressStageId::DocumentAnalysis, entry);

    try {
        if (evidence_key && app_.db_manager.content_analysis_cache().find_unavailable(*evidence_key)) {
            handle_document_failure(entry, {}, already_renamed, false, document_only);
            app_.mark_progress_stage_item_skipped(ProgressStageId::DocumentAnalysis, entry);
            return;
        }
        if (cached_analysis) {
            reuse_evidence(entry, *cached_analysis, already_renamed, document_only);
        } else {
            analyze(entry, evidence_key, already_renamed, document_only);
        }
        app_.mark_progress_stage_item_completed(ProgressStageId::DocumentAnalysis, entry);
    } catch (const std::exception& ex) {
        if (evidence_key && dynamic_cast<const ContentAnalysisUnavailable*>(&ex) && !app_.stop_analysis.load() &&
            !run.update_stop()) {
            app_.db_manager.content_analysis_cache().store_unavailable(*evidence_key, ex.what());
        }
        handle_document_failure(entry, ex.what(), already_renamed, true, document_only);
        app_.mark_progress_stage_item_skipped(ProgressStageId::DocumentAnalysis, entry);
    }
}

void DocumentStage::cache_date(const FileEntry& entry) {
    if (run.add_document_date && !run.documents.dates.contains(run.entry_key(entry))) {
        const auto date = DocumentTextAnalyzer::extract_creation_date(Utils::utf8_to_path(entry.full_path));
        if (date) {
            run.documents.dates.emplace(run.entry_key(entry), *date);
        }
    }
}

void DocumentStage::handle_document_failure(const FileEntry& entry, const std::string& reason, bool already_renamed,
                                            bool log_failure, bool document_only) {
    if (log_failure) {
        app_.append_progress(
            to_utf8(app_.tr("[DOC-ERROR] %1 (%2)")
                        .arg(QString::fromStdString(entry.file_name), QString::fromStdString(reason))));
        if (app_.core_logger) {
            const char* fallback_action = "falling back to filename-based categorization";
            if (run.rename_documents_only) {
                fallback_action = "keeping the original filename in rename-only mode";
            } else if (document_only) {
                fallback_action = "restoring the original filename as the cached suggestion";
            }
            app_.core_logger->warn("Document analysis failed for '{}': {}; {}.", entry.file_name, reason,
                                   fallback_action);
        }
    }
    if (document_only && run.content_refresh_keys.contains(run.entry_key(entry)))
        return;
    if (!run.rename_documents_only && !document_only) {
        run.other_entries.push_back(entry);
    }
    const std::string suggested_name = already_renamed ? std::string() : entry.file_name;
    const std::string prompt_name = entry.file_name;
    run.documents.info.emplace(
        run.entry_key(entry),
        ContentInfo{suggested_name, std::nullopt, prompt_name,
                    AnalysisCoordinator::build_document_prompt_path(entry.full_path, prompt_name, {}), false});
    if (run.rename_documents_only) {
        run.persist_progress(entry, suggested_name, true);
    }
    if (document_only) {
        run.update_cached_suggestion(run.documents.cached_indices, entry, suggested_name);
    }
}

void DocumentStage::reuse_evidence(const FileEntry& entry, const ContentAnalysisCache::Evidence& cached_analysis,
                                   bool already_renamed, bool document_only) {
    const bool refreshed = run.complete_content_refresh(entry, run.rename_documents_only);
    app_.append_progress(
        to_utf8(app_.tr("[DOC] Using cached suggestion for %1").arg(QString::fromStdString(entry.file_name))));
    const std::string suggested_name = already_renamed ? std::string() : cached_analysis.suggested_name;
    const std::string prompt_name =
        AnalysisCoordinator::resolve_document_prompt_name(entry.file_name, cached_analysis.suggested_name);
    run.documents.info.emplace(run.entry_key(entry),
                               ContentInfo{suggested_name, std::nullopt, prompt_name,
                                           AnalysisCoordinator::build_document_prompt_path(entry.full_path, prompt_name,
                                                                                           cached_analysis.description),
                                           !suggested_name.empty()});
    if (run.rename_documents_only) {
        run.persist_progress(entry, suggested_name, true);
    }
    if (!run.rename_documents_only && (!document_only || refreshed)) {
        run.documents.for_llm.push_back(entry);
    }
}

void DocumentStage::analyze(const FileEntry& entry, const std::optional<ContentAnalysisCache::Key>& evidence_key,
                            bool already_renamed, bool document_only) {
    app_.append_progress(to_utf8(app_.tr("[DOC] Analyzing %1").arg(QString::fromStdString(entry.file_name))));
    if (!llm) {
        llm = app_.make_llm_client();
        if (!llm) {
            throw std::runtime_error("Failed to create LLM client.");
        }
        llm->set_prompt_logging_enabled(app_.should_log_prompts());
    }
    const auto analysis = doc_analyzer->analyze(Utils::utf8_to_path(entry.full_path), *llm);
    if (evidence_key) {
        app_.db_manager.content_analysis_cache().store(*evidence_key, {analysis.suggested_name, analysis.summary});
    }
    const bool refreshed = run.complete_content_refresh(entry, run.rename_documents_only);
    const std::string suggested_name = already_renamed ? std::string() : analysis.suggested_name;
    const std::string prompt_name =
        AnalysisCoordinator::resolve_document_prompt_name(entry.file_name, analysis.suggested_name);
    const std::string prompt_path =
        AnalysisCoordinator::build_document_prompt_path(entry.full_path, prompt_name, analysis.summary);
    if (!run.rename_documents_only) {
        run.persist_progress(entry, suggested_name, false);
    }
    run.documents.info.emplace(run.entry_key(entry), ContentInfo{suggested_name, std::nullopt, prompt_name, prompt_path,
                                                                 !suggested_name.empty()});
    if (run.rename_documents_only) {
        run.persist_progress(entry, suggested_name, true);
    }
    if (document_only && !refreshed) {
        run.update_cached_suggestion(run.documents.cached_indices, entry, suggested_name);
    }
    if (!run.rename_documents_only && (!document_only || refreshed)) {
        run.documents.for_llm.push_back(entry);
    }
}
}  // namespace analysis_detail

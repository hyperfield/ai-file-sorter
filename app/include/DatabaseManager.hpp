#ifndef DATABASEMANAGER_HPP
#define DATABASEMANAGER_HPP

#include "CategoryLanguage.hpp"
#include "ContentAnalysisCache.hpp"
#include "Types.hpp"
#include <string>
#include <map>
#include <vector>
#include <unordered_map>
#include <optional>
#include <sqlite3.h>

class IStorageProvider;

class DatabaseManager {
public:
    explicit DatabaseManager(std::string config_dir);
    ~DatabaseManager();

    /**
     * @brief Uses the active provider's path comparison rules for cache operations.
     * @param provider Provider that outlives cache operations, as with ResultsCoordinator.
     * Defaults to native filesystem comparison until a provider is selected.
     */
    void set_storage_provider(const IStorageProvider& provider);

    /** @brief Borrow the disposable content-evidence cache. @return A connection-scoped cache handle. */
    ContentAnalysisCache content_analysis_cache() const;

    bool is_file_already_categorized(const std::string &file_name);
    struct ResolvedCategory {
        int taxonomy_id;
        std::string category;
        std::string subcategory;
        std::string target_folder_relative_path;
        std::string folder_tree_routing_explanation;
        bool folder_tree_mode{false};
        bool target_folder_suggested_new{false};
        bool target_folder_exists{false};
        bool folder_tree_allow_new_folders{false};
    };

    ResolvedCategory resolve_category(const std::string& category,
                                      const std::string& subcategory);
    /** @brief Store user-constrained labels without family aliases, fuzzy matching or style normalization. */
    ResolvedCategory resolve_literal_category(const std::string& category, const std::string& subcategory);
    ResolvedCategory resolve_category_for_language(const std::string& category,
                                                   const std::string& subcategory,
                                                   CategoryLanguage language);
    std::optional<ResolvedCategory> get_category_translation(int taxonomy_id,
                                                             CategoryLanguage language) const;
    ResolvedCategory localize_category(const ResolvedCategory& resolved,
                                       CategoryLanguage language) const;
    CategorizedFile localize_categorized_file(const CategorizedFile& entry,
                                              CategoryLanguage language) const;
    bool upsert_category_translation(int taxonomy_id,
                                     CategoryLanguage language,
                                     const std::string& category,
                                     const std::string& subcategory);

    bool insert_or_update_file_with_categorization(const std::string& file_name,
                                                   const std::string& file_type,
                                                   const std::string& dir_path,
                                                   const ResolvedCategory& resolved,
                                                   bool used_consistency_hints,
                                                   const std::string& suggested_name = "",
                                                   bool rename_only = false,
                                                   bool rename_applied = false);
    /** @brief Provenance for validated whitelist results; legacy/unvalidated rows have an empty policy. */
    std::string get_categorization_policy(const std::string& dir_path, const std::string& file_name,
                                         FileType file_type);
    bool set_categorization_policy(const std::string& dir_path, const std::string& file_name,
                                   FileType file_type, const std::string& policy);
    /**
     * @brief Cached routing decision for an existing destination folder tree.
     */
    struct FolderTreeRoutingRecord {
        std::string destination_root;
        std::string tree_fingerprint;
        bool allow_new_folders{false};
        std::string semantic_category;
        std::string semantic_subcategory;
        std::string semantic_target_folder;
        std::string best_existing_folder;
        int best_existing_score{0};
        std::string target_folder_relative_path;
        bool target_folder_suggested_new{false};
        bool target_folder_exists{false};
    };

    /**
     * @brief Inserts or updates a cached folder-tree routing decision.
     * @param file_name File name used for cache identity.
     * @param file_type File type label, "F" or "D".
     * @param dir_path Directory path used for cache identity.
     * @param record Routing metadata to persist.
     * @return True when the routing row was written.
     */
    bool insert_or_update_folder_tree_routing(const std::string& file_name,
                                              const std::string& file_type,
                                              const std::string& dir_path,
                                              const FolderTreeRoutingRecord& record);

    /**
     * @brief Looks up a cached folder-tree routing decision for the current tree and semantic result.
     * @param file_name File name used for cache identity.
     * @param file_type File type.
     * @param dir_path Directory path used for cache identity.
     * @param destination_root Destination root used to build the folder tree.
     * @param tree_fingerprint Fingerprint of the current folder tree.
     * @param allow_new_folders Whether new folder suggestions are enabled.
     * @param semantic_category Semantic category used for routing.
     * @param semantic_subcategory Semantic subcategory used for routing.
     * @return Cached routing record when an exact context match exists.
     */
    std::optional<FolderTreeRoutingRecord> get_folder_tree_routing(
        const std::string& file_name,
        FileType file_type,
        const std::string& dir_path,
        const std::string& destination_root,
        const std::string& tree_fingerprint,
        bool allow_new_folders,
        const std::string& semantic_category,
        const std::string& semantic_subcategory);

    std::vector<std::string> get_dir_contents_from_db(const std::string &dir_path);
    /**
     * @brief Replace the source cache row after a successful same-directory review rename.
     * @param directory Original directory, also the destination directory.
     * @param original_name Previously cached leaf name.
     * @param type Storage entry type.
     * @param final_name Applied filename to store as the accepted suggestion.
     * @param category Category and routing metadata resolved by the review host.
     * @param used_hints Whether consistency hints contributed to the original result.
     * @param rename_only Whether the destination row is for rename-only review.
     * @return True if both cache changes committed, otherwise the original row is retained.
     */
    bool record_file_rename(const std::string& directory,
                            const std::string& original_name,
                            FileType type,
                            const std::string& final_name,
                            const ResolvedCategory& category,
                            bool used_hints,
                            bool rename_only);

    bool remove_file_categorization(const std::string& dir_path,
                                    const std::string& file_name,
                                    const FileType file_type);
    std::vector<CategorizedFile> remove_empty_categorizations(const std::string& dir_path);

    std::vector<CategorizedFile> get_categorized_files(const std::string &directory_path);
    std::vector<CategorizedFile> get_categorized_files_recursive(const std::string& directory_path);
    std::optional<CategorizedFile> get_categorized_file(const std::string& dir_path,
                                                        const std::string& file_name,
                                                        FileType file_type);

    /**
     * @brief Looks up a cached category/subcategory for a specific directory+file.
     * @param dir_path Directory path used for cache scoping.
     * @param file_name File name to resolve.
     * @param file_type File or directory.
     * @return Pair of category/subcategory strings when present; empty when not found.
     */
    std::vector<std::string>
        get_categorization_from_db(const std::string& dir_path,
                                   const std::string& file_name,
                                   FileType file_type);
    void increment_taxonomy_frequency(int taxonomy_id);
    std::vector<std::pair<std::string, std::string>>
        get_taxonomy_snapshot(std::size_t max_entries,
                              CategoryLanguage language = CategoryLanguage::English) const;
    std::vector<std::pair<std::string, std::string>>
        get_recent_categories_for_extension(const std::string& extension,
                                            FileType file_type,
                                            std::size_t limit) const;
    /**
     * @brief Clears all cached file and directory categorization rows.
     * @param clear_taxonomy When true, also clears taxonomy, alias, and translation tables.
     * @return True when the cache rows were removed successfully.
     */
    bool clear_all_categorizations(bool clear_taxonomy = false);
    bool clear_directory_categorizations(const std::string& dir_path,
                                         bool recursive = false);
    bool has_categorization_style_conflict(const std::string& dir_path,
                                           bool desired_style,
                                           bool recursive = false) const;
    std::optional<bool> get_directory_categorization_style(const std::string& dir_path) const;

private:
    bool initialize_path_comparison();
    bool ensure_path_aliases() const;
    std::string path_comparison_key(const std::string& path) const;
    std::vector<CategorizedFile> read_cached_entries(sqlite3_stmt* statement) const;

    struct TaxonomyEntry {
        int id;
        std::string category;
        std::string subcategory;
        std::string normalized_category;
        std::string normalized_subcategory;
    };

    void initialize_schema();
    void initialize_taxonomy_schema();
    void load_taxonomy_cache();
    void load_translation_cache();
    /**
     * @brief Migrates legacy category and subcategory labels to current canonical taxonomy labels.
     * @return True when any taxonomy, alias, translation, or cached file rows were updated.
     */
    bool migrate_legacy_taxonomy_labels();
    /**
     * @brief Repairs stored Unicode keys and merges equivalent rows transactionally.
     * @return True when the keys are current or the migration committed successfully.
     */
    bool migrate_taxonomy_normalization();
    /**
     * @brief Recomputes taxonomy frequencies from cached file categorizations.
     */
    void refresh_taxonomy_frequencies();
    std::string normalize_label(const std::string& input) const;
    static double string_similarity(const std::string& a, const std::string& b);
    static std::string make_key(const std::string& norm_category,
                                const std::string& norm_subcategory);
    static std::string make_translation_entry_key(int taxonomy_id,
                                                  CategoryLanguage language);
    static std::string make_translation_lookup_key(CategoryLanguage language,
                                                   const std::string& norm_category,
                                                   const std::string& norm_subcategory);
    std::pair<int, double> find_fuzzy_match(const std::string& norm_category,
                                            const std::string& norm_subcategory) const;
    int resolve_existing_taxonomy(const std::string& key,
                                   const std::string& norm_category,
                                   const std::string& norm_subcategory) const;
    ResolvedCategory build_resolved_category(int taxonomy_id,
                                             const std::string& fallback_category,
                                             const std::string& fallback_subcategory,
                                             const std::string& norm_category,
                                             const std::string& norm_subcategory);
    int create_taxonomy_entry(const std::string& category,
                              const std::string& subcategory,
                              const std::string& norm_category,
                              const std::string& norm_subcategory);
    int find_existing_taxonomy_id(const std::string& norm_category,
                                  const std::string& norm_subcategory) const;
    void ensure_alias_mapping(int taxonomy_id,
                              const std::string& norm_category,
                              const std::string& norm_subcategory);
    const TaxonomyEntry* find_taxonomy_entry(int taxonomy_id) const;

    std::map<std::string, std::string> cached_results;
    std::string get_cached_category(const std::string &file_name);
    void load_cache();
    bool file_exists_in_db(const std::string &file_name, const std::string &file_path);

    sqlite3* db;
    mutable sqlite3_stmt* data_version_statement_{nullptr};
    sqlite3_stmt* categorized_file_statement_{nullptr};
    const IStorageProvider* storage_provider_{nullptr};
    mutable bool path_aliases_ready_{false};
    mutable int path_aliases_data_version_{0};
    const std::string config_dir;
    const std::string db_file;
    std::vector<TaxonomyEntry> taxonomy_entries;
    std::unordered_map<std::string, int> canonical_lookup;
    std::unordered_map<std::string, int> alias_lookup;
    std::unordered_map<int, size_t> taxonomy_index;
    std::unordered_map<std::string, ResolvedCategory> translation_entries;
    std::unordered_map<std::string, int> translation_lookup;

    static bool is_duplicate_category(
        const std::vector<std::pair<std::string, std::string>>& results,
        const std::pair<std::string, std::string>& candidate);
    std::optional<std::pair<std::string, std::string>> build_recent_category_candidate(
        const char* file_name_text,
        const char* category_text,
        const char* subcategory_text,
        const std::string& normalized_extension,
        bool has_extension) const;
};

#endif

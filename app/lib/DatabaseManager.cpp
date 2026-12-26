#include "TextEncoding.hpp"
#include "DatabaseManager.hpp"
#include "DatabaseTaxonomyNormalizer.hpp"
#include "Types.hpp"
#include "Logger.hpp"
#include "Utils.hpp"
#include "SqliteSavepoint.hpp"
#include "StorageProvider.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iostream>
#include <initializer_list>
#include <memory>
#include <optional>
#include <new>
#include <string_view>
#include <utility>
#include <unordered_set>
#include <vector>

#include <sqlite3.h>
#include <QStringDecoder>
#include <spdlog/spdlog.h>
#include <spdlog/fmt/fmt.h>

namespace {
constexpr double kSimilarityThreshold = 0.85;
// Keep routes chosen by the previous lexical override policy out of model-driven reviews.
constexpr std::string_view kRoutingCachePolicy = "greedy-folder-llm-v8:";
constexpr std::string_view kLiteralCategoryPrefix = "literal:";

std::string literal_category_key(const std::string& label) {
    return std::string(kLiteralCategoryPrefix) + QString::fromStdString(label)
        .normalized(QString::NormalizationForm_C).toCaseFolded().toStdString();
}
constexpr char kLegacyMusicCategoryNormalized[] = "music";
constexpr char kCanonicalAudioCategoryDisplay[] = "Audio";
constexpr char kLegacyInstallerBuildersNormalized[] = "installer builders";
constexpr char kCanonicalInstallerToolsDisplay[] = "Installer Tools";

bool apply_legacy_display_label_migrations(const std::string& normalized_category,
                                           const std::string& normalized_subcategory,
                                           std::string& category,
                                           std::string& subcategory) {
    bool changed = false;

    if (normalized_category == kLegacyMusicCategoryNormalized) {
        category = kCanonicalAudioCategoryDisplay;
        changed = true;
    }

    if (normalized_subcategory == kLegacyInstallerBuildersNormalized) {
        subcategory = kCanonicalInstallerToolsDisplay;
        changed = true;
    }

    return changed;
}

template <typename... Args>
void db_log(spdlog::level::level_enum level, const char* fmt, Args&&... args) {
    auto message = fmt::format(fmt::runtime(fmt), std::forward<Args>(args)...);
    if (auto logger = Logger::get_logger("core_logger")) {
        logger->log(level, "{}", message);
    } else {
        std::fprintf(stderr, "%s\n", message.c_str());
    }
}

bool is_duplicate_column_error(const char *error_msg) {
    if (!error_msg) {
        return false;
    }
    std::string message(error_msg);
    std::transform(message.begin(), message.end(), message.begin(), [](unsigned char c) {
        return static_cast<char>(TextEncoding::ascii_lower(c));
    });
    return message.find("duplicate column name") != std::string::npos;
}

std::string to_lower_copy(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(TextEncoding::ascii_lower(c));
    });
    return value;
}

std::string language_storage_key(CategoryLanguage language) {
    return to_lower_copy(categoryLanguageDisplay(language));
}

std::string extract_extension_lower(const std::string& file_name) {
    const auto pos = file_name.find_last_of('.');
    if (pos == std::string::npos || pos + 1 >= file_name.size()) {
        return std::string();
    }
    std::string ext = file_name.substr(pos);
    return to_lower_copy(ext);
}

struct StatementDeleter {
    void operator()(sqlite3_stmt* stmt) const {
        if (stmt) {
            sqlite3_finalize(stmt);
        }
    }
};

using StatementPtr = std::unique_ptr<sqlite3_stmt, StatementDeleter>;

// Hold SQLite's connection mutex across binding and stepping a reused statement.
class ConnectionLock {
public:
    explicit ConnectionLock(sqlite3* db) : mutex_(sqlite3_db_mutex(db)) { sqlite3_mutex_enter(mutex_); }
    ~ConnectionLock() { sqlite3_mutex_leave(mutex_); }
    ConnectionLock(const ConnectionLock&) = delete;
    ConnectionLock& operator=(const ConnectionLock&) = delete;
private:
    sqlite3_mutex* mutex_;
};

class StatementReset {
public:
    explicit StatementReset(sqlite3_stmt* statement) : statement_(statement) {}
    ~StatementReset() {
        sqlite3_reset(statement_);
        sqlite3_clear_bindings(statement_);
    }
    StatementReset(const StatementReset&) = delete;
    StatementReset& operator=(const StatementReset&) = delete;
private:
    sqlite3_stmt* statement_;
};

StatementPtr prepare_statement(sqlite3* db, const char* sql) {
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return StatementPtr{};
    }
    return StatementPtr(raw);
}

bool delete_cache_rows(sqlite3* db, const char* sql, std::initializer_list<std::string_view> values) {
    auto statement = prepare_statement(db, sql);
    if (!statement) {
        db_log(spdlog::level::err, "Failed to prepare cache deletion: {}", sqlite3_errmsg(db));
        return false;
    }
    int parameter = 1;
    for (const auto value : values) {
        if (sqlite3_bind_text(statement.get(), parameter++, value.data(),
                              static_cast<int>(value.size()), SQLITE_TRANSIENT) != SQLITE_OK) return false;
    }
    if (sqlite3_step(statement.get()) != SQLITE_DONE) {
        db_log(spdlog::level::err, "Failed to delete cache entries: {}", sqlite3_errmsg(db));
        return false;
    }
    return true;
}

std::string trim_copy(std::string value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())).trimmed().toStdString();
}

bool has_label_content(const std::string& value) {
    return !trim_copy(value).empty();
}

std::string strip_inline_translation_label_artifacts(std::string value, bool category_label)
{
    const std::vector<std::string_view> labels = category_label
        ? std::vector<std::string_view>{"subcategory", "sub category", "sub_category"}
        : std::vector<std::string_view>{"category", "main category", "main_category"};
    const std::string lower = to_lower_copy(value);

    for (std::size_t idx = 0; idx < lower.size(); ++idx) {
        const char delimiter = lower[idx];
        if (delimiter != ',' && delimiter != ';' && delimiter != '-') {
            continue;
        }

        std::size_t label_start = idx + 1;
        while (label_start < lower.size() &&
               TextEncoding::ascii_space(static_cast<unsigned char>(lower[label_start]))) {
            ++label_start;
        }

        for (const std::string_view label : labels) {
            if (label_start + label.size() > lower.size()) {
                continue;
            }
            if (lower.compare(label_start, label.size(), label) != 0) {
                continue;
            }

            const std::size_t after_label = label_start + label.size();
            if (after_label == lower.size() ||
                TextEncoding::ascii_space(static_cast<unsigned char>(lower[after_label])) ||
                lower[after_label] == ':' ||
                lower[after_label] == '=') {
                value.resize(idx);
                return trim_copy(std::move(value));
            }
        }
    }

    return trim_copy(std::move(value));
}

std::optional<CategorizedFile> build_categorized_entry(sqlite3_stmt* stmt) {
    const char *file_dir_path = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
    const char *file_name = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
    const char *file_type = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 2));
    const char *category = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 3));
    const char *subcategory = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 4));
    const char *suggested_name = nullptr;
    if (sqlite3_column_count(stmt) > 5) {
        suggested_name = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 5));
    }
    std::string dir_path = file_dir_path ? file_dir_path : "";
    std::string name = file_name ? file_name : "";
    std::string type_str = file_type ? file_type : "";
    std::string cat = Utils::sanitize_path_label(category ? category : "");
    std::string subcat = Utils::sanitize_path_label(subcategory ? subcategory : "");
    std::string suggested = Utils::sanitize_path_label(suggested_name ? suggested_name : "");

    int taxonomy_id = 0;
    if (sqlite3_column_count(stmt) > 6 && sqlite3_column_type(stmt, 6) != SQLITE_NULL) {
        taxonomy_id = sqlite3_column_int(stmt, 6);
    }
    bool used_consistency = false;
    if (sqlite3_column_count(stmt) > 7 && sqlite3_column_type(stmt, 7) != SQLITE_NULL) {
        used_consistency = sqlite3_column_int(stmt, 7) != 0;
    }
    bool rename_only = false;
    if (sqlite3_column_count(stmt) > 8 && sqlite3_column_type(stmt, 8) != SQLITE_NULL) {
        rename_only = sqlite3_column_int(stmt, 8) != 0;
    }
    bool rename_applied = false;
    if (sqlite3_column_count(stmt) > 9 && sqlite3_column_type(stmt, 9) != SQLITE_NULL) {
        rename_applied = sqlite3_column_int(stmt, 9) != 0;
    }

    const bool has_labels = has_label_content(cat) && has_label_content(subcat);
    const bool has_suggestion = has_label_content(suggested);
    if (!rename_only && !has_labels && !has_suggestion) {
        return std::nullopt;
    }

    FileType file_type_enum = (type_str == "F") ? FileType::File : FileType::Directory;
    CategorizedFile entry{dir_path, name, file_type_enum, cat, subcat, taxonomy_id};
    entry.from_cache = true;
    entry.used_consistency_hints = used_consistency;
    entry.suggested_name = suggested;
    entry.rename_only = rename_only;
    entry.rename_applied = rename_applied;
    entry.canonical_category = cat;
    entry.canonical_subcategory = subcat;
    return entry;
}

} // namespace

DatabaseManager::DatabaseManager(std::string config_dir)
    : db(nullptr),
      config_dir(std::move(config_dir)),
      db_file(this->config_dir + "/" +
              Utils::getenv_utf8("CATEGORIZATION_CACHE_FILE").value_or("categorization_results.db")) {
    if (db_file.empty()) {
        db_log(spdlog::level::err, "Error: Database path is empty");
        return;
    }

    if (sqlite3_open(db_file.c_str(), &db) != SQLITE_OK) {
        db_log(spdlog::level::err, "Can't open database: {}", sqlite3_errmsg(db));
        db = nullptr;
        return;
    }

    sqlite3_extended_result_codes(db, 1);

    if (!initialize_path_comparison()) {
        db_log(spdlog::level::err, "Failed to initialize cache path comparison: {}", sqlite3_errmsg(db));
        sqlite3_close(db);
        db = nullptr;
        return;
    }
    initialize_schema();
    initialize_taxonomy_schema();
    if (!migrate_taxonomy_normalization()) {
        db_log(spdlog::level::err, "Taxonomy key migration failed; leaving the existing cache unchanged");
        sqlite3_close(db);
        db = nullptr;
        return;
    }
    load_taxonomy_cache();
    if (migrate_legacy_taxonomy_labels()) {
        load_taxonomy_cache();
    }
    load_translation_cache();
}

DatabaseManager::~DatabaseManager() {
    sqlite3_finalize(categorized_file_statement_);
    sqlite3_finalize(data_version_statement_);
    if (db) {
        sqlite3_close(db);
        db = nullptr;
    }
}

void DatabaseManager::set_storage_provider(const IStorageProvider& provider) {
    storage_provider_ = &provider;
    path_aliases_ready_ = false;
    cached_results.clear();
}

ContentAnalysisCache DatabaseManager::content_analysis_cache() const {
    return ContentAnalysisCache(db, [this] { return ensure_path_aliases(); });
}

bool DatabaseManager::ensure_path_aliases() const {
    if (!db) return false;
    ConnectionLock lock(db);
    int version;
    {
        if (!data_version_statement_ &&
            sqlite3_prepare_v2(db, "PRAGMA main.data_version;", -1, &data_version_statement_, nullptr) != SQLITE_OK) {
            return false;
        }
        StatementReset reset(data_version_statement_);
        if (sqlite3_step(data_version_statement_) != SQLITE_ROW) return false;
        version = sqlite3_column_int(data_version_statement_, 0);
    }
    if (path_aliases_ready_ && version == path_aliases_data_version_) return true;
    path_aliases_ready_ = false;

    // Keep provider-dependent keys off disk. Raw cache columns retain their ordinary SQLite indexes.
    // TEMP triggers track this connection's writes; data_version detects writes by other connections.
    SqliteSavepoint rebuild(db);
    if (!rebuild) return false;
    const auto exec = [&](const std::string& sql) {
        if (sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK) {
            db_log(spdlog::level::err, "Failed to refresh cache path lookup: {}", sqlite3_errmsg(db));
            return false;
        }
        return true;
    };
    if (!exec("CREATE TEMP TABLE IF NOT EXISTS aifs_path_alias "
              "(path TEXT PRIMARY KEY, comparison_key TEXT NOT NULL);"
              "CREATE INDEX IF NOT EXISTS temp.idx_aifs_path_alias_key ON aifs_path_alias(comparison_key, path);"
              "DELETE FROM temp.aifs_path_alias;")) return false;

    const std::vector<std::pair<std::string, std::vector<std::string>>> tables{
        {"file_categorization", {"file_name", "dir_path"}},
        {"folder_tree_routing", {"file_name", "dir_path", "destination_root"}},
        {"content_analysis_cache", {"source_path", "dir_path"}}
    };
    for (const auto& [table, columns] : tables) {
        std::string remember;
        std::string changed_columns;
        for (const auto& column : columns) {
            if (!exec("INSERT OR IGNORE INTO temp.aifs_path_alias(path, comparison_key) "
                      "SELECT path, aifs_path_key(path) FROM (SELECT DISTINCT " + column +
                      " AS path FROM main." + table + ") "
                      "WHERE path NOT IN (SELECT path FROM temp.aifs_path_alias);")) return false;
            remember += "INSERT OR IGNORE INTO aifs_path_alias(path, comparison_key) VALUES(NEW." + column +
                        ", aifs_path_key(NEW." + column + "));";
            if (!changed_columns.empty()) changed_columns += ',';
            changed_columns += column;
        }
        if (!exec("CREATE TEMP TRIGGER IF NOT EXISTS aifs_remember_" + table +
                  "_insert AFTER INSERT ON main." + table + " BEGIN " + remember + " END;" +
                  "CREATE TEMP TRIGGER IF NOT EXISTS aifs_remember_" + table +
                  "_update AFTER UPDATE OF " + changed_columns + " ON main." + table +
                  " BEGIN " + remember + " END;")) return false;
    }
    if (!rebuild.commit()) return false;
    path_aliases_data_version_ = version;
    path_aliases_ready_ = true;
    return true;
}

std::string DatabaseManager::path_comparison_key(const std::string& path) const {
    return storage_provider_ ? storage_provider_->comparison_key(path) : Utils::filesystem_comparison_key(path);
}

bool DatabaseManager::initialize_path_comparison() {
    const auto key = [](sqlite3_context* context, int, sqlite3_value** values) {
        try {
            const auto* text = reinterpret_cast<const char*>(sqlite3_value_text(values[0]));
            if (!text) {
                sqlite3_result_null(context);
                return;
            }
            const auto* manager = static_cast<const DatabaseManager*>(sqlite3_user_data(context));
            const auto result = manager->path_comparison_key(std::string(text, sqlite3_value_bytes(values[0])));
            sqlite3_result_text(context, result.data(), static_cast<int>(result.size()), SQLITE_TRANSIENT);
        } catch (const std::bad_alloc&) {
            sqlite3_result_error_nomem(context);
        } catch (...) {
            sqlite3_result_error(context, "Storage path comparison failed", -1);
        }
    };
    const auto within = [](sqlite3_context* context, int, sqlite3_value** values) {
        try {
            const auto* manager = static_cast<const DatabaseManager*>(sqlite3_user_data(context));
            const auto read_key = [&](int index) {
                const auto* text = reinterpret_cast<const char*>(sqlite3_value_text(values[index]));
                return manager->path_comparison_key(text
                    ? std::string(text, sqlite3_value_bytes(values[index])) : std::string());
            };
            const auto path = read_key(0);
            auto directory = read_key(1);
            bool matches = path == directory;
            if (!matches && sqlite3_value_int(values[2])) {
                if (!directory.empty()) {
                    const char separator = directory.find('\\') != std::string::npos ? '\\' : '/';
                    if (directory.back() != separator) directory.push_back(separator);
                }
                matches = path.starts_with(directory);
            }
            sqlite3_result_int(context, matches ? 1 : 0);
        } catch (const std::bad_alloc&) {
            sqlite3_result_error_nomem(context);
        } catch (...) {
            sqlite3_result_error(context, "Storage directory comparison failed", -1);
        }
    };
    // These functions follow the active provider. Do not mark them deterministic or persist indexes using them.
    return sqlite3_create_function_v2(db, "aifs_path_key", 1, SQLITE_UTF8, this, key, nullptr, nullptr, nullptr) == SQLITE_OK &&
           sqlite3_create_function_v2(db, "aifs_path_within", 3, SQLITE_UTF8, this, within, nullptr, nullptr, nullptr) == SQLITE_OK;
}

std::vector<CategorizedFile> DatabaseManager::read_cached_entries(sqlite3_stmt* statement) const {
    std::vector<CategorizedFile> entries;
    std::unordered_map<std::string, size_t> seen;
    while (sqlite3_step(statement) == SQLITE_ROW) {
        if (auto entry = build_categorized_entry(statement)) {
            const auto key = path_comparison_key(entry->file_path) + '\0' +
                             path_comparison_key(entry->file_name) + '\0' +
                             std::to_string(static_cast<int>(entry->type));
            const auto [found, inserted] = seen.emplace(key, entries.size());
            if (inserted) {
                entries.push_back(std::move(*entry));
            } else {
                entries[found->second].rename_applied |= entry->rename_applied;
            }
        }
    }
    return entries;
}

void DatabaseManager::initialize_schema() {
    if (!db) return;

    if (!content_analysis_cache().initialize()) {
        db_log(spdlog::level::warn, "Failed to initialize content analysis cache: {}", sqlite3_errmsg(db));
    }

    const char *create_table_sql = R"(
        CREATE TABLE IF NOT EXISTS file_categorization (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            file_name TEXT NOT NULL,
            file_type TEXT NOT NULL,
            dir_path TEXT NOT NULL,
            category TEXT NOT NULL,
            subcategory TEXT,
            suggested_name TEXT,
            taxonomy_id INTEGER,
            categorization_style INTEGER DEFAULT 0,
            rename_only INTEGER DEFAULT 0,
            rename_applied INTEGER DEFAULT 0,
            categorization_policy TEXT NOT NULL DEFAULT '',
            timestamp DATETIME DEFAULT CURRENT_TIMESTAMP,
            UNIQUE(file_name, file_type, dir_path)
        );
    )";

    char *error_msg = nullptr;
    if (sqlite3_exec(db, create_table_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to create file_categorization table: {}", error_msg);
        sqlite3_free(error_msg);
    }

    const char *add_column_sql = "ALTER TABLE file_categorization ADD COLUMN taxonomy_id INTEGER;";
    if (sqlite3_exec(db, add_column_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        if (!is_duplicate_column_error(error_msg)) {
            db_log(spdlog::level::warn, "Failed to add taxonomy_id column: {}", error_msg ? error_msg : "");
        }
        if (error_msg) {
            sqlite3_free(error_msg);
        }
    }

    error_msg = nullptr;
    if (sqlite3_exec(db, "ALTER TABLE file_categorization ADD COLUMN categorization_policy TEXT NOT NULL DEFAULT '';",
                     nullptr, nullptr, &error_msg) != SQLITE_OK) {
        if (!is_duplicate_column_error(error_msg)) {
            db_log(spdlog::level::warn, "Failed to add categorization_policy column: {}", error_msg ? error_msg : "");
        }
        sqlite3_free(error_msg);
    }

    const char *add_style_column_sql =
        "ALTER TABLE file_categorization ADD COLUMN categorization_style INTEGER DEFAULT 0;";
    if (sqlite3_exec(db, add_style_column_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        if (!is_duplicate_column_error(error_msg)) {
            db_log(spdlog::level::warn, "Failed to add categorization_style column: {}", error_msg ? error_msg : "");
        }
        if (error_msg) {
            sqlite3_free(error_msg);
        }
    }

    const char *add_suggested_name_column_sql =
        "ALTER TABLE file_categorization ADD COLUMN suggested_name TEXT;";
    if (sqlite3_exec(db, add_suggested_name_column_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        if (!is_duplicate_column_error(error_msg)) {
            db_log(spdlog::level::warn, "Failed to add suggested_name column: {}", error_msg ? error_msg : "");
        }
        if (error_msg) {
            sqlite3_free(error_msg);
        }
    }

    const char *add_rename_only_column_sql =
        "ALTER TABLE file_categorization ADD COLUMN rename_only INTEGER DEFAULT 0;";
    if (sqlite3_exec(db, add_rename_only_column_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        if (!is_duplicate_column_error(error_msg)) {
            db_log(spdlog::level::warn, "Failed to add rename_only column: {}", error_msg ? error_msg : "");
        }
        if (error_msg) {
            sqlite3_free(error_msg);
        }
    }

    const char *add_rename_applied_column_sql =
        "ALTER TABLE file_categorization ADD COLUMN rename_applied INTEGER DEFAULT 0;";
    if (sqlite3_exec(db, add_rename_applied_column_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        if (!is_duplicate_column_error(error_msg)) {
            db_log(spdlog::level::warn, "Failed to add rename_applied column: {}", error_msg ? error_msg : "");
        }
        if (error_msg) {
            sqlite3_free(error_msg);
        }
    }

    const char *create_index_sql =
        "CREATE INDEX IF NOT EXISTS idx_file_categorization_taxonomy ON file_categorization(taxonomy_id);"
        "CREATE INDEX IF NOT EXISTS idx_file_categorization_directory ON file_categorization(dir_path);";
    if (sqlite3_exec(db, create_index_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to create taxonomy index: {}", error_msg);
        sqlite3_free(error_msg);
    }

    const char *create_routing_table_sql = R"(
        CREATE TABLE IF NOT EXISTS folder_tree_routing (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            file_name TEXT NOT NULL,
            file_type TEXT NOT NULL,
            dir_path TEXT NOT NULL,
            destination_root TEXT NOT NULL,
            tree_fingerprint TEXT NOT NULL,
            allow_new_folders INTEGER NOT NULL DEFAULT 0,
            semantic_category TEXT NOT NULL,
            semantic_subcategory TEXT NOT NULL,
            semantic_target_folder TEXT,
            best_existing_folder TEXT,
            best_existing_score INTEGER DEFAULT 0,
            target_folder_relative_path TEXT NOT NULL,
            target_folder_suggested_new INTEGER DEFAULT 0,
            target_folder_exists INTEGER DEFAULT 0,
            updated_at DATETIME DEFAULT CURRENT_TIMESTAMP,
            UNIQUE(file_name, file_type, dir_path, destination_root, tree_fingerprint,
                   allow_new_folders, semantic_category, semantic_subcategory)
        );
    )";
    if (sqlite3_exec(db, create_routing_table_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to create folder_tree_routing table: {}", error_msg);
        sqlite3_free(error_msg);
    }

    const char *create_routing_lookup_index_sql =
        "CREATE INDEX IF NOT EXISTS idx_folder_tree_routing_lookup "
        "ON folder_tree_routing(file_name, file_type, dir_path, destination_root, tree_fingerprint);"
        "CREATE INDEX IF NOT EXISTS idx_folder_tree_routing_directory ON folder_tree_routing(dir_path);";
    if (sqlite3_exec(db, create_routing_lookup_index_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to create folder_tree_routing lookup index: {}", error_msg);
        sqlite3_free(error_msg);
    }
}

void DatabaseManager::initialize_taxonomy_schema() {
    if (!db) return;

    const char *taxonomy_sql = R"(
        CREATE TABLE IF NOT EXISTS category_taxonomy (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            canonical_category TEXT NOT NULL,
            canonical_subcategory TEXT NOT NULL,
            normalized_category TEXT NOT NULL,
            normalized_subcategory TEXT NOT NULL,
            frequency INTEGER DEFAULT 0,
            UNIQUE(normalized_category, normalized_subcategory)
        );
    )";

    char *error_msg = nullptr;
    if (sqlite3_exec(db, taxonomy_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to create category_taxonomy table: {}", error_msg);
        sqlite3_free(error_msg);
    }

    const char *alias_sql = R"(
        CREATE TABLE IF NOT EXISTS category_alias (
            alias_category_norm TEXT NOT NULL,
            alias_subcategory_norm TEXT NOT NULL,
            taxonomy_id INTEGER NOT NULL,
            PRIMARY KEY(alias_category_norm, alias_subcategory_norm),
            FOREIGN KEY(taxonomy_id) REFERENCES category_taxonomy(id)
        );
    )";
    if (sqlite3_exec(db, alias_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to create category_alias table: {}", error_msg);
        sqlite3_free(error_msg);
    }

    const char *alias_index_sql =
        "CREATE INDEX IF NOT EXISTS idx_category_alias_taxonomy ON category_alias(taxonomy_id);";
    if (sqlite3_exec(db, alias_index_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to create alias index: {}", error_msg);
        sqlite3_free(error_msg);
    }

    const char* translation_sql = R"(
        CREATE TABLE IF NOT EXISTS category_translation (
            taxonomy_id INTEGER NOT NULL,
            language TEXT NOT NULL,
            category TEXT NOT NULL,
            subcategory TEXT NOT NULL,
            normalized_category TEXT NOT NULL,
            normalized_subcategory TEXT NOT NULL,
            updated_at DATETIME DEFAULT CURRENT_TIMESTAMP,
            PRIMARY KEY(taxonomy_id, language),
            FOREIGN KEY(taxonomy_id) REFERENCES category_taxonomy(id)
        );
    )";
    if (sqlite3_exec(db, translation_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to create category_translation table: {}", error_msg);
        sqlite3_free(error_msg);
    }

    const char* translation_lookup_index_sql =
        "CREATE INDEX IF NOT EXISTS idx_category_translation_lookup "
        "ON category_translation(language, normalized_category, normalized_subcategory);";
    if (sqlite3_exec(db, translation_lookup_index_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to create translation lookup index: {}", error_msg);
        sqlite3_free(error_msg);
    }
}

bool DatabaseManager::migrate_taxonomy_normalization() {
    if (!db) {
        return false;
    }

    const auto exec = [&](const char* sql) {
        if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK) {
            db_log(spdlog::level::err, "Failed to migrate taxonomy keys: {}", sqlite3_errmsg(db));
            return false;
        }
        return true;
    };
    if (!exec("BEGIN IMMEDIATE;")) {
        return false;
    }
    struct Transaction {
        sqlite3* connection;
        bool committed{false};
        ~Transaction() {
            if (!committed) {
                sqlite3_exec(connection, "ROLLBACK;", nullptr, nullptr, nullptr);
            }
        }
    } transaction{db};
    const auto text = [](sqlite3_stmt* stmt, int column) {
        const auto* value = reinterpret_cast<const char*>(sqlite3_column_text(stmt, column));
        return value ? std::string(value, static_cast<size_t>(sqlite3_column_bytes(stmt, column))) : std::string();
    };
    const auto valid_utf8 = [](const std::string& value) {
        QStringDecoder decoder(QStringDecoder::Utf8);
        const QString decoded = decoder(QByteArrayView(value.data(), static_cast<qsizetype>(value.size())));
        return !decoder.hasError();
    };
    const auto step = [&](sqlite3_stmt* stmt) {
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            db_log(spdlog::level::err, "Failed to migrate taxonomy keys: {}", sqlite3_errmsg(db));
            return false;
        }
        sqlite3_reset(stmt);
        sqlite3_clear_bindings(stmt);
        return true;
    };

    struct TaxonomyRow {
        int id;
        std::string category_key;
        std::string subcategory_key;
    };
    struct AliasRow {
        int taxonomy_id;
        std::string category_key;
        std::string subcategory_key;
    };
    struct TranslationRow {
        int taxonomy_id;
        std::string language;
        std::string category;
        std::string subcategory;
        std::string category_key;
        std::string subcategory_key;
        std::optional<std::string> updated_at;
    };
    std::vector<TaxonomyRow> rows;
    std::vector<AliasRow> aliases;
    std::vector<TranslationRow> translations;
    std::unordered_map<std::string, int> owners;
    std::unordered_map<int, int> redirects;
    std::unordered_map<int, sqlite3_int64> frequencies;
    bool changed = false;
    {
        StatementPtr stmt = prepare_statement(db,
            "SELECT id, canonical_category, canonical_subcategory, normalized_category, "
            "normalized_subcategory, frequency FROM category_taxonomy ORDER BY id;");
        if (!stmt) return false;
        int rc;
        while ((rc = sqlite3_step(stmt.get())) == SQLITE_ROW) {
            const int id = sqlite3_column_int(stmt.get(), 0);
            const bool literal = text(stmt.get(), 3).starts_with(kLiteralCategoryPrefix);
            const std::string category = literal ? text(stmt.get(), 3) : normalize_label(text(stmt.get(), 1));
            const std::string subcategory = literal ? text(stmt.get(), 4) :
                DatabaseTaxonomyNormalizer::strip_trailing_stopwords(normalize_label(text(stmt.get(), 2)));
            const auto [owner, inserted] = owners.emplace(make_key(category, subcategory), id);
            const int target = owner->second;
            redirects.emplace(id, target);
            frequencies[target] += sqlite3_column_int64(stmt.get(), 5);
            changed |= !inserted || category != text(stmt.get(), 3) || subcategory != text(stmt.get(), 4);
            rows.push_back({id, category, subcategory});
        }
        if (rc != SQLITE_DONE) return false;
    }
    const auto target_id = [&](int id) {
        const auto found = redirects.find(id);
        return found == redirects.end() ? id : found->second;
    };
    {
        StatementPtr stmt = prepare_statement(db,
            "SELECT taxonomy_id, alias_category_norm, alias_subcategory_norm "
            "FROM category_alias ORDER BY taxonomy_id, alias_category_norm, alias_subcategory_norm;");
        if (!stmt) return false;
        int rc;
        while ((rc = sqlite3_step(stmt.get())) == SQLITE_ROW) {
            const int id = sqlite3_column_int(stmt.get(), 0);
            const auto category = text(stmt.get(), 1);
            const auto subcategory = text(stmt.get(), 2);
            // Damaged aliases have no original display label from which to recover their spelling.
            if (!valid_utf8(category) || !valid_utf8(subcategory)) {
                changed = true;
                continue;
            }
            const auto category_key = category.starts_with(kLiteralCategoryPrefix) ? category : normalize_label(category);
            const auto subcategory_key = subcategory.starts_with(kLiteralCategoryPrefix) ? subcategory : normalize_label(subcategory);
            if (category_key.empty() || subcategory_key.empty() ||
                owners.contains(make_key(category_key, subcategory_key))) {
                changed = true;
                continue;
            }
            changed |= target_id(id) != id || category != category_key || subcategory != subcategory_key;
            aliases.push_back({target_id(id), category_key, subcategory_key});
        }
        if (rc != SQLITE_DONE) return false;
    }
    {
        StatementPtr stmt = prepare_statement(db,
            "SELECT taxonomy_id, language, category, subcategory, normalized_category, "
            "normalized_subcategory, updated_at FROM category_translation ORDER BY taxonomy_id, language;");
        if (!stmt) return false;
        int rc;
        while ((rc = sqlite3_step(stmt.get())) == SQLITE_ROW) {
            const int id = sqlite3_column_int(stmt.get(), 0);
            const auto category = text(stmt.get(), 2);
            const auto subcategory = text(stmt.get(), 3);
            const auto category_key = normalize_label(category);
            const auto subcategory_key = normalize_label(subcategory);
            changed |= target_id(id) != id || category_key != text(stmt.get(), 4) ||
                       subcategory_key != text(stmt.get(), 5);
            translations.push_back({target_id(id), text(stmt.get(), 1), category, subcategory,
                category_key, subcategory_key, sqlite3_column_type(stmt.get(), 6) == SQLITE_NULL
                    ? std::nullopt : std::optional<std::string>(text(stmt.get(), 6))});
        }
        if (rc != SQLITE_DONE) return false;
    }
    if (changed) {
        // Temporary keys allow equivalent rows and key swaps to be repaired without UNIQUE conflicts.
        if (!exec("DELETE FROM category_alias; DELETE FROM category_translation; "
                  "UPDATE category_taxonomy SET normalized_category = char(0) || id, normalized_subcategory = '';")) {
            return false;
        }
        StatementPtr retarget = prepare_statement(db,
            "UPDATE file_categorization SET taxonomy_id = ? WHERE taxonomy_id = ?;");
        StatementPtr remove = prepare_statement(db, "DELETE FROM category_taxonomy WHERE id = ?;");
        StatementPtr update = prepare_statement(db,
            "UPDATE category_taxonomy SET normalized_category = ?, normalized_subcategory = ?, frequency = ? WHERE id = ?;");
        if (!retarget || !remove || !update) return false;
        for (const auto& row : rows) {
            const int target = target_id(row.id);
            if (target != row.id) {
                sqlite3_bind_int(retarget.get(), 1, target);
                sqlite3_bind_int(retarget.get(), 2, row.id);
                if (!step(retarget.get())) return false;
                sqlite3_bind_int(remove.get(), 1, row.id);
                if (!step(remove.get())) return false;
            } else {
                sqlite3_bind_text(update.get(), 1, row.category_key.c_str(), -1, SQLITE_TRANSIENT);
                sqlite3_bind_text(update.get(), 2, row.subcategory_key.c_str(), -1, SQLITE_TRANSIENT);
                sqlite3_bind_int64(update.get(), 3, frequencies.at(row.id));
                sqlite3_bind_int(update.get(), 4, row.id);
                if (!step(update.get())) return false;
            }
        }
        StatementPtr alias = prepare_statement(db,
            "INSERT OR IGNORE INTO category_alias (taxonomy_id, alias_category_norm, alias_subcategory_norm) VALUES (?, ?, ?);");
        if (!alias) return false;
        for (const auto& row : aliases) {
            sqlite3_bind_int(alias.get(), 1, row.taxonomy_id);
            sqlite3_bind_text(alias.get(), 2, row.category_key.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(alias.get(), 3, row.subcategory_key.c_str(), -1, SQLITE_TRANSIENT);
            if (!step(alias.get())) return false;
        }
        StatementPtr translation = prepare_statement(db,
            "INSERT INTO category_translation (taxonomy_id, language, category, subcategory, "
            "normalized_category, normalized_subcategory, updated_at) VALUES (?, ?, ?, ?, ?, ?, ?) "
            "ON CONFLICT(taxonomy_id, language) DO UPDATE SET category = excluded.category, "
            "subcategory = excluded.subcategory, normalized_category = excluded.normalized_category, "
            "normalized_subcategory = excluded.normalized_subcategory, updated_at = excluded.updated_at "
            "WHERE COALESCE(excluded.updated_at, '') > COALESCE(category_translation.updated_at, '');");
        if (!translation) return false;
        for (const auto& row : translations) {
            sqlite3_bind_int(translation.get(), 1, row.taxonomy_id);
            sqlite3_bind_text(translation.get(), 2, row.language.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(translation.get(), 3, row.category.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(translation.get(), 4, row.subcategory.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(translation.get(), 5, row.category_key.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(translation.get(), 6, row.subcategory_key.c_str(), -1, SQLITE_TRANSIENT);
            if (row.updated_at) {
                sqlite3_bind_text(translation.get(), 7, row.updated_at->c_str(), -1, SQLITE_TRANSIENT);
            } else {
                sqlite3_bind_null(translation.get(), 7);
            }
            if (!step(translation.get())) return false;
        }
    }
    if (!exec("COMMIT;")) return false;
    transaction.committed = true;
    return true;
}

void DatabaseManager::load_taxonomy_cache() {
    taxonomy_entries.clear();
    canonical_lookup.clear();
    alias_lookup.clear();
    taxonomy_index.clear();

    if (!db) return;

    sqlite3_stmt *stmt = nullptr;
    const char *select_taxonomy =
        "SELECT id, canonical_category, canonical_subcategory, "
        "normalized_category, normalized_subcategory, frequency FROM category_taxonomy;";

    if (sqlite3_prepare_v2(db, select_taxonomy, -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            TaxonomyEntry entry;
            entry.id = sqlite3_column_int(stmt, 0);
            entry.category = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
            entry.subcategory = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 2));
            entry.normalized_category = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 3));
            entry.normalized_subcategory = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 4));

            taxonomy_index[entry.id] = taxonomy_entries.size();
            taxonomy_entries.push_back(entry);
            canonical_lookup[make_key(entry.normalized_category, entry.normalized_subcategory)] = entry.id;
        }
    } else {
        db_log(spdlog::level::err, "Failed to load taxonomy cache: {}", sqlite3_errmsg(db));
    }
    if (stmt) sqlite3_finalize(stmt);

    const char *select_alias =
        "SELECT alias_category_norm, alias_subcategory_norm, taxonomy_id FROM category_alias;";
    if (sqlite3_prepare_v2(db, select_alias, -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            std::string alias_cat = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
            std::string alias_subcat = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
            int taxonomy_id = sqlite3_column_int(stmt, 2);

            alias_lookup[make_key(alias_cat, alias_subcat)] = taxonomy_id;
        }
    } else {
        db_log(spdlog::level::err, "Failed to load category aliases: {}", sqlite3_errmsg(db));
    }
    if (stmt) sqlite3_finalize(stmt);
}

void DatabaseManager::load_translation_cache() {
    translation_entries.clear();
    translation_lookup.clear();

    if (!db) {
        return;
    }

    sqlite3_stmt* stmt = nullptr;
    const char* select_translation =
        "SELECT taxonomy_id, language, category, subcategory, normalized_category, normalized_subcategory "
        "FROM category_translation;";

    if (sqlite3_prepare_v2(db, select_translation, -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const int taxonomy_id = sqlite3_column_int(stmt, 0);
            const char* language_text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            const char* category_text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            const char* subcategory_text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            const char* normalized_category = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            const char* normalized_subcategory = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));

            CategoryLanguage language = categoryLanguageFromString(QString::fromStdString(language_text ? language_text : ""));
            ResolvedCategory translated{
                taxonomy_id,
                category_text ? category_text : "",
                subcategory_text ? subcategory_text : ""
            };
            translation_entries[make_translation_entry_key(taxonomy_id, language)] = translated;
            translation_lookup[make_translation_lookup_key(language,
                                                           normalized_category ? normalized_category : "",
                                                           normalized_subcategory ? normalized_subcategory : "")] = taxonomy_id;
        }
    } else {
        db_log(spdlog::level::err, "Failed to load category translations: {}", sqlite3_errmsg(db));
    }
    if (stmt) {
        sqlite3_finalize(stmt);
    }
}

bool DatabaseManager::migrate_legacy_taxonomy_labels() {
    if (!db) {
        return false;
    }

    struct LegacyTaxonomyRow {
        int id;
        std::string category;
        std::string subcategory;
        std::string normalized_category;
        std::string normalized_subcategory;
    };

    struct LegacyFileRow {
        int id;
        std::string category;
        std::string subcategory;
    };

    const auto update_file_row = [&](int row_id,
                                     const std::string& category,
                                     const std::string& subcategory,
                                     int taxonomy_id) -> bool {
        static constexpr char kUpdateFileSql[] =
            "UPDATE file_categorization SET category = ?, subcategory = ?, taxonomy_id = ? WHERE id = ?;";
        StatementPtr update_stmt = prepare_statement(db, kUpdateFileSql);
        if (!update_stmt) {
            db_log(spdlog::level::err, "Failed to prepare file migration update: {}", sqlite3_errmsg(db));
            return false;
        }

        sqlite3_bind_text(update_stmt.get(), 1, category.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(update_stmt.get(), 2, subcategory.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(update_stmt.get(), 3, taxonomy_id);
        sqlite3_bind_int(update_stmt.get(), 4, row_id);
        if (sqlite3_step(update_stmt.get()) != SQLITE_DONE) {
            db_log(spdlog::level::err, "Failed to update migrated file row {}: {}", row_id, sqlite3_errmsg(db));
            return false;
        }

        return true;
    };

    const auto retarget_legacy_taxonomy = [&](const LegacyTaxonomyRow& legacy_row,
                                              const ResolvedCategory& target) -> bool {
        ensure_alias_mapping(target.taxonomy_id,
                             legacy_row.normalized_category,
                             legacy_row.normalized_subcategory);

        static constexpr char kMoveAliasesSql[] =
            "UPDATE OR IGNORE category_alias SET taxonomy_id = ? WHERE taxonomy_id = ?;";
        StatementPtr move_aliases_stmt = prepare_statement(db, kMoveAliasesSql);
        if (!move_aliases_stmt) {
            db_log(spdlog::level::err, "Failed to prepare alias migration: {}", sqlite3_errmsg(db));
            return false;
        }
        sqlite3_bind_int(move_aliases_stmt.get(), 1, target.taxonomy_id);
        sqlite3_bind_int(move_aliases_stmt.get(), 2, legacy_row.id);
        if (sqlite3_step(move_aliases_stmt.get()) != SQLITE_DONE) {
            db_log(spdlog::level::err, "Failed to migrate aliases for taxonomy {}: {}", legacy_row.id, sqlite3_errmsg(db));
            return false;
        }

        static constexpr char kDeleteLegacyTranslationsSql[] =
            "DELETE FROM category_translation WHERE taxonomy_id = ?;";
        StatementPtr delete_translations_stmt = prepare_statement(db, kDeleteLegacyTranslationsSql);
        if (!delete_translations_stmt) {
            db_log(spdlog::level::err, "Failed to prepare translation cleanup: {}", sqlite3_errmsg(db));
            return false;
        }
        sqlite3_bind_int(delete_translations_stmt.get(), 1, legacy_row.id);
        if (sqlite3_step(delete_translations_stmt.get()) != SQLITE_DONE) {
            db_log(spdlog::level::err, "Failed to delete legacy translations for taxonomy {}: {}", legacy_row.id, sqlite3_errmsg(db));
            return false;
        }

        static constexpr char kRetargetTaxonomyReferencesSql[] =
            "UPDATE file_categorization SET taxonomy_id = ? WHERE taxonomy_id = ?;";
        StatementPtr retarget_files_stmt = prepare_statement(db, kRetargetTaxonomyReferencesSql);
        if (!retarget_files_stmt) {
            db_log(spdlog::level::err, "Failed to prepare taxonomy reference migration: {}", sqlite3_errmsg(db));
            return false;
        }
        sqlite3_bind_int(retarget_files_stmt.get(), 1, target.taxonomy_id);
        sqlite3_bind_int(retarget_files_stmt.get(), 2, legacy_row.id);
        if (sqlite3_step(retarget_files_stmt.get()) != SQLITE_DONE) {
            db_log(spdlog::level::err, "Failed to retarget cached rows from taxonomy {}: {}", legacy_row.id, sqlite3_errmsg(db));
            return false;
        }

        static constexpr char kDeleteLegacyTaxonomySql[] =
            "DELETE FROM category_taxonomy WHERE id = ?;";
        StatementPtr delete_taxonomy_stmt = prepare_statement(db, kDeleteLegacyTaxonomySql);
        if (!delete_taxonomy_stmt) {
            db_log(spdlog::level::err, "Failed to prepare taxonomy cleanup: {}", sqlite3_errmsg(db));
            return false;
        }
        sqlite3_bind_int(delete_taxonomy_stmt.get(), 1, legacy_row.id);
        if (sqlite3_step(delete_taxonomy_stmt.get()) != SQLITE_DONE) {
            db_log(spdlog::level::err, "Failed to delete legacy taxonomy row {}: {}", legacy_row.id, sqlite3_errmsg(db));
            return false;
        }

        return true;
    };

    std::vector<LegacyTaxonomyRow> legacy_taxonomy_rows;
    static constexpr char kSelectLegacyTaxonomySql[] =
        "SELECT id, canonical_category, canonical_subcategory, normalized_category, normalized_subcategory "
        "FROM category_taxonomy "
        "WHERE normalized_category = ? OR normalized_subcategory = ?;";
    StatementPtr taxonomy_stmt = prepare_statement(db, kSelectLegacyTaxonomySql);
    if (!taxonomy_stmt) {
        db_log(spdlog::level::err, "Failed to prepare legacy taxonomy scan: {}", sqlite3_errmsg(db));
        return false;
    }
    sqlite3_bind_text(taxonomy_stmt.get(), 1, kLegacyMusicCategoryNormalized, -1, SQLITE_STATIC);
    sqlite3_bind_text(taxonomy_stmt.get(), 2, kLegacyInstallerBuildersNormalized, -1, SQLITE_STATIC);
    while (sqlite3_step(taxonomy_stmt.get()) == SQLITE_ROW) {
        const char* category_text = reinterpret_cast<const char*>(sqlite3_column_text(taxonomy_stmt.get(), 1));
        const char* subcategory_text = reinterpret_cast<const char*>(sqlite3_column_text(taxonomy_stmt.get(), 2));
        const char* normalized_category_text = reinterpret_cast<const char*>(sqlite3_column_text(taxonomy_stmt.get(), 3));
        const char* normalized_subcategory_text = reinterpret_cast<const char*>(sqlite3_column_text(taxonomy_stmt.get(), 4));
        legacy_taxonomy_rows.push_back({
            sqlite3_column_int(taxonomy_stmt.get(), 0),
            category_text ? category_text : "",
            subcategory_text ? subcategory_text : "",
            normalized_category_text ? normalized_category_text : "",
            normalized_subcategory_text ? normalized_subcategory_text : "",
        });
    }

    std::vector<LegacyFileRow> legacy_file_rows;
    static constexpr char kSelectLegacyFilesSql[] =
        "SELECT id, category, subcategory "
        "FROM file_categorization "
        "WHERE (lower(trim(category)) = ? OR lower(trim(subcategory)) = ?) "
        "AND (taxonomy_id IS NULL OR taxonomy_id NOT IN "
        "(SELECT id FROM category_taxonomy WHERE normalized_category LIKE 'literal:%'));";
    StatementPtr file_stmt = prepare_statement(db, kSelectLegacyFilesSql);
    if (!file_stmt) {
        db_log(spdlog::level::err, "Failed to prepare legacy file scan: {}", sqlite3_errmsg(db));
        return false;
    }
    sqlite3_bind_text(file_stmt.get(), 1, kLegacyMusicCategoryNormalized, -1, SQLITE_STATIC);
    sqlite3_bind_text(file_stmt.get(), 2, kLegacyInstallerBuildersNormalized, -1, SQLITE_STATIC);
    while (sqlite3_step(file_stmt.get()) == SQLITE_ROW) {
        const char* category_text = reinterpret_cast<const char*>(sqlite3_column_text(file_stmt.get(), 1));
        const char* subcategory_text = reinterpret_cast<const char*>(sqlite3_column_text(file_stmt.get(), 2));
        legacy_file_rows.push_back({
            sqlite3_column_int(file_stmt.get(), 0),
            category_text ? category_text : "",
            subcategory_text ? subcategory_text : "",
        });
    }

    if (legacy_taxonomy_rows.empty() && legacy_file_rows.empty()) {
        return false;
    }

    taxonomy_stmt.reset();
    file_stmt.reset();

    char* error_msg = nullptr;
    if (sqlite3_exec(db, "BEGIN IMMEDIATE TRANSACTION;", nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to begin legacy taxonomy migration: {}", error_msg ? error_msg : sqlite3_errmsg(db));
        sqlite3_free(error_msg);
        return false;
    }

    bool changed = false;
    bool success = true;

    for (const auto& legacy_row : legacy_taxonomy_rows) {
        std::string target_category = legacy_row.category;
        std::string target_subcategory = legacy_row.subcategory;
        if (!apply_legacy_display_label_migrations(legacy_row.normalized_category,
                                                   legacy_row.normalized_subcategory,
                                                   target_category,
                                                   target_subcategory)) {
            continue;
        }

        const ResolvedCategory target = resolve_category(target_category, target_subcategory);
        if (target.taxonomy_id <= 0 || !retarget_legacy_taxonomy(legacy_row, target)) {
            success = false;
            break;
        }
        changed = true;
    }

    for (const auto& legacy_row : legacy_file_rows) {
        if (!success) {
            break;
        }

        const std::string normalized_category = normalize_label(legacy_row.category);
        const std::string normalized_subcategory = normalize_label(legacy_row.subcategory);
        std::string target_category = legacy_row.category;
        std::string target_subcategory = legacy_row.subcategory;
        if (!apply_legacy_display_label_migrations(normalized_category,
                                                   normalized_subcategory,
                                                   target_category,
                                                   target_subcategory)) {
            continue;
        }

        const ResolvedCategory target = resolve_category(target_category, target_subcategory);
        if (target.taxonomy_id <= 0 ||
            !update_file_row(legacy_row.id, target.category, target.subcategory, target.taxonomy_id)) {
            success = false;
            break;
        }
        changed = true;
    }

    if (success) {
        refresh_taxonomy_frequencies();
    }

    const char* finish_sql = success ? "COMMIT;" : "ROLLBACK;";
    if (sqlite3_exec(db, finish_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to finish legacy taxonomy migration: {}", error_msg ? error_msg : sqlite3_errmsg(db));
        sqlite3_free(error_msg);
        return false;
    }
    if (error_msg) {
        sqlite3_free(error_msg);
    }

    if (!success) {
        return false;
    }

    if (changed) {
        db_log(spdlog::level::info, "Migrated legacy taxonomy labels to canonical Audio/Installer Tools labels");
    }
    return changed;
}

void DatabaseManager::refresh_taxonomy_frequencies() {
    if (!db) {
        return;
    }

    static constexpr char kRefreshFrequenciesSql[] =
        "UPDATE category_taxonomy "
        "SET frequency = (SELECT COUNT(*) FROM file_categorization WHERE taxonomy_id = category_taxonomy.id);";
    char* error_msg = nullptr;
    if (sqlite3_exec(db, kRefreshFrequenciesSql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to refresh taxonomy frequencies: {}", error_msg ? error_msg : sqlite3_errmsg(db));
        sqlite3_free(error_msg);
    }
}

std::string DatabaseManager::normalize_label(const std::string &input) const {
    return DatabaseTaxonomyNormalizer::normalize_label(input);
}

std::string DatabaseManager::make_translation_entry_key(int taxonomy_id,
                                                        CategoryLanguage language) {
    return fmt::format("{}|{}", taxonomy_id, language_storage_key(language));
}

std::string DatabaseManager::make_translation_lookup_key(CategoryLanguage language,
                                                         const std::string& norm_category,
                                                         const std::string& norm_subcategory) {
    return fmt::format("{}|{}|{}",
                       language_storage_key(language),
                       norm_category,
                       norm_subcategory);
}

double DatabaseManager::string_similarity(const std::string &a, const std::string &b) {
    return DatabaseTaxonomyNormalizer::string_similarity(a, b);
}

std::string DatabaseManager::make_key(const std::string &norm_category,
                                      const std::string &norm_subcategory) {
    return norm_category + "::" + norm_subcategory;
}

int DatabaseManager::create_taxonomy_entry(const std::string &category,
                                           const std::string &subcategory,
                                           const std::string &norm_category,
                                           const std::string &norm_subcategory) {
    if (!db) return -1;

    const char *sql = R"(
        INSERT INTO category_taxonomy
            (canonical_category, canonical_subcategory, normalized_category, normalized_subcategory, frequency)
        VALUES (?, ?, ?, ?, 0);
    )";

    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to prepare taxonomy insert: {}", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_text(stmt, 1, category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, subcategory.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, norm_category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, norm_subcategory.c_str(), -1, SQLITE_TRANSIENT);

    int step_rc = sqlite3_step(stmt);
    int extended_rc = sqlite3_extended_errcode(db);
    sqlite3_finalize(stmt);

    if (step_rc != SQLITE_DONE) {
        if (extended_rc == SQLITE_CONSTRAINT_UNIQUE ||
            extended_rc == SQLITE_CONSTRAINT_PRIMARYKEY ||
            extended_rc == SQLITE_CONSTRAINT) {
            return find_existing_taxonomy_id(norm_category, norm_subcategory);
        }

        db_log(spdlog::level::err, "Failed to insert taxonomy entry: {}", sqlite3_errmsg(db));
        return -1;
    }

    int new_id = static_cast<int>(sqlite3_last_insert_rowid(db));
    TaxonomyEntry entry{new_id, category, subcategory, norm_category, norm_subcategory};
    taxonomy_index[new_id] = taxonomy_entries.size();
    taxonomy_entries.push_back(entry);
    canonical_lookup[make_key(norm_category, norm_subcategory)] = new_id;
    return new_id;
}

int DatabaseManager::find_existing_taxonomy_id(const std::string &norm_category,
                                               const std::string &norm_subcategory) const {
    if (!db) return -1;

    const char *select_sql =
        "SELECT id FROM category_taxonomy WHERE normalized_category = ? AND normalized_subcategory = ? LIMIT 1;";
    sqlite3_stmt *stmt = nullptr;
    int existing_id = -1;

    if (sqlite3_prepare_v2(db, select_sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, norm_category.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, norm_subcategory.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            existing_id = sqlite3_column_int(stmt, 0);
        }
    }

    if (stmt) {
        sqlite3_finalize(stmt);
    }
    return existing_id;
}

void DatabaseManager::ensure_alias_mapping(int taxonomy_id,
                                           const std::string &norm_category,
                                           const std::string &norm_subcategory) {
    if (!db) return;

    std::string key = make_key(norm_category, norm_subcategory);

    auto canonical_it = canonical_lookup.find(key);
    if (canonical_it != canonical_lookup.end() && canonical_it->second == taxonomy_id) {
        return; // Already canonical form
    }

    if (alias_lookup.find(key) != alias_lookup.end()) {
        return;
    }

    const char *sql = R"(
        INSERT OR IGNORE INTO category_alias (alias_category_norm, alias_subcategory_norm, taxonomy_id)
        VALUES (?, ?, ?);
    )";

    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to prepare alias insert: {}", sqlite3_errmsg(db));
        return;
    }

    sqlite3_bind_text(stmt, 1, norm_category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, norm_subcategory.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, taxonomy_id);

    if (sqlite3_step(stmt) != SQLITE_DONE) {
        db_log(spdlog::level::err, "Failed to insert alias: {}", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return;
    }

    sqlite3_finalize(stmt);
    alias_lookup[key] = taxonomy_id;
}

const DatabaseManager::TaxonomyEntry *DatabaseManager::find_taxonomy_entry(int taxonomy_id) const {
    auto it = taxonomy_index.find(taxonomy_id);
    if (it == taxonomy_index.end()) {
        return nullptr;
    }
    size_t idx = it->second;
    if (idx >= taxonomy_entries.size()) {
        return nullptr;
    }
    return &taxonomy_entries[idx];
}

std::pair<int, double> DatabaseManager::find_fuzzy_match(
    const std::string& norm_category,
    const std::string& norm_subcategory) const {
    if (taxonomy_entries.empty()) {
        return {-1, 0.0};
    }

    double best_score = 0.0;
    int best_id = -1;
    for (const auto &entry : taxonomy_entries) {
        if (entry.normalized_category.starts_with(kLiteralCategoryPrefix)) continue;
        double category_score = string_similarity(norm_category, entry.normalized_category);
        double subcategory_score =
            string_similarity(norm_subcategory, entry.normalized_subcategory);
        double combined = (category_score + subcategory_score) / 2.0;
        if (combined > best_score) {
            best_score = combined;
            best_id = entry.id;
        }
    }

    if (best_id != -1 && best_score >= kSimilarityThreshold) {
        return {best_id, best_score};
    }
    return {-1, best_score};
}

int DatabaseManager::resolve_existing_taxonomy(const std::string& key,
                                               const std::string& norm_category,
                                               const std::string& norm_subcategory) const {
    auto alias_it = alias_lookup.find(key);
    if (alias_it != alias_lookup.end()) {
        return alias_it->second;
    }

    auto canonical_it = canonical_lookup.find(key);
    if (canonical_it != canonical_lookup.end()) {
        return canonical_it->second;
    }

    auto [best_id, score] = find_fuzzy_match(norm_category, norm_subcategory);
    return best_id;
}

DatabaseManager::ResolvedCategory DatabaseManager::build_resolved_category(
    int taxonomy_id,
    const std::string& fallback_category,
    const std::string& fallback_subcategory,
    const std::string& norm_category,
    const std::string& norm_subcategory) {

    ResolvedCategory result{-1, fallback_category, fallback_subcategory};

    if (taxonomy_id == -1) {
        taxonomy_id = create_taxonomy_entry(fallback_category, fallback_subcategory,
                                            norm_category, norm_subcategory);
    }

    if (taxonomy_id != -1) {
        ensure_alias_mapping(taxonomy_id, norm_category, norm_subcategory);
        if (const auto *entry = find_taxonomy_entry(taxonomy_id)) {
            result.taxonomy_id = entry->id;
            result.category = entry->category;
            result.subcategory = entry->subcategory;
        } else {
            result.taxonomy_id = taxonomy_id;
        }
    } else {
        result.category = fallback_category;
        result.subcategory = fallback_subcategory;
    }

    return result;
}

DatabaseManager::ResolvedCategory
DatabaseManager::resolve_category(const std::string &category,
                                  const std::string &subcategory) {
    ResolvedCategory result{-1, category, subcategory};
    if (!db) {
        return result;
    }

    // Preserve a previously selected literal identity through review, apply and cache round trips.
    const auto literal = canonical_lookup.find(make_key(literal_category_key(category), literal_category_key(subcategory)));
    if (literal != canonical_lookup.end()) return ResolvedCategory{literal->second, category, subcategory};

    const auto normalized = DatabaseTaxonomyNormalizer::normalize_category(category, subcategory);
    std::string key = make_key(normalized.normalized_category, normalized.match_subcategory);

    int taxonomy_id = resolve_existing_taxonomy(key,
                                                normalized.normalized_category,
                                                normalized.match_subcategory);
    if (taxonomy_id == -1 &&
        normalized.match_subcategory != normalized.normalized_subcategory) {
        const std::string raw_key = make_key(normalized.normalized_category,
                                             normalized.normalized_subcategory);
        taxonomy_id = resolve_existing_taxonomy(raw_key,
                                                normalized.normalized_category,
                                                normalized.normalized_subcategory);
    }
    return build_resolved_category(taxonomy_id,
                                   normalized.category,
                                   normalized.subcategory,
                                   normalized.normalized_category,
                                   normalized.match_subcategory);
}

DatabaseManager::ResolvedCategory
DatabaseManager::resolve_literal_category(const std::string& category, const std::string& subcategory) {
    if (!db || category.empty() || subcategory.empty()) return {-1, category, subcategory};
    const auto main_key = literal_category_key(category);
    const auto sub_key = literal_category_key(subcategory);
    const auto found = canonical_lookup.find(make_key(main_key, sub_key));
    const int id = found == canonical_lookup.end()
        ? create_taxonomy_entry(category, subcategory, main_key, sub_key) : found->second;
    return {id, category, subcategory};
}

DatabaseManager::ResolvedCategory
DatabaseManager::resolve_category_for_language(const std::string& category,
                                               const std::string& subcategory,
                                               CategoryLanguage language) {
    if (language == CategoryLanguage::English || !db) {
        return resolve_category(category, subcategory);
    }

    std::string trimmed_category = trim_copy(category);
    std::string trimmed_subcategory = trim_copy(subcategory);
    if (trimmed_category.empty()) {
        return resolve_category(category, subcategory);
    }
    if (trimmed_subcategory.empty()) {
        trimmed_subcategory = "General";
    }

    const std::string normalized_category = normalize_label(trimmed_category);
    const std::string normalized_subcategory = normalize_label(trimmed_subcategory);
    const std::string stripped_subcategory =
        DatabaseTaxonomyNormalizer::strip_trailing_stopwords(normalized_subcategory);

    const auto lookup_translation = [&](const std::string& norm_subcategory) -> int {
        const auto it = translation_lookup.find(make_translation_lookup_key(language,
                                                                            normalized_category,
                                                                            norm_subcategory));
        return it != translation_lookup.end() ? it->second : -1;
    };

    int taxonomy_id = lookup_translation(stripped_subcategory);
    if (taxonomy_id == -1 && stripped_subcategory != normalized_subcategory) {
        taxonomy_id = lookup_translation(normalized_subcategory);
    }
    if (taxonomy_id != -1) {
        if (const auto* entry = find_taxonomy_entry(taxonomy_id)) {
            return ResolvedCategory{entry->id, entry->category, entry->subcategory};
        }
        return ResolvedCategory{taxonomy_id, trimmed_category, trimmed_subcategory};
    }

    return resolve_category(category, subcategory);
}

std::optional<DatabaseManager::ResolvedCategory>
DatabaseManager::get_category_translation(int taxonomy_id,
                                          CategoryLanguage language) const {
    if (language == CategoryLanguage::English || taxonomy_id <= 0) {
        return std::nullopt;
    }
    const auto it = translation_entries.find(make_translation_entry_key(taxonomy_id, language));
    if (it == translation_entries.end()) {
        return std::nullopt;
    }
    return it->second;
}

DatabaseManager::ResolvedCategory
DatabaseManager::localize_category(const ResolvedCategory& resolved,
                                   CategoryLanguage language) const {
    if (language == CategoryLanguage::English || resolved.taxonomy_id <= 0) {
        return resolved;
    }
    if (const auto translated = get_category_translation(resolved.taxonomy_id, language)) {
        return *translated;
    }
    if (const auto* entry = find_taxonomy_entry(resolved.taxonomy_id)) {
        return ResolvedCategory{entry->id, entry->category, entry->subcategory};
    }
    return resolved;
}

CategorizedFile DatabaseManager::localize_categorized_file(const CategorizedFile& entry,
                                                           CategoryLanguage language) const {
    CategorizedFile localized = entry;
    if (localized.canonical_category.empty()) {
        localized.canonical_category = entry.category;
    }
    if (localized.canonical_subcategory.empty()) {
        localized.canonical_subcategory = entry.subcategory;
    }
    if (const auto translated = get_category_translation(entry.taxonomy_id, language)) {
        localized.category = translated->category;
        localized.subcategory = translated->subcategory;
    }
    return localized;
}

bool DatabaseManager::upsert_category_translation(int taxonomy_id,
                                                  CategoryLanguage language,
                                                  const std::string& category,
                                                  const std::string& subcategory) {
    if (!db || taxonomy_id <= 0 || language == CategoryLanguage::English) {
        return false;
    }

    const std::string sanitized_category = strip_inline_translation_label_artifacts(
        Utils::sanitize_path_label(category),
        true);
    const std::string sanitized_subcategory = strip_inline_translation_label_artifacts(
        Utils::sanitize_path_label(subcategory),
        false);
    if (sanitized_category.empty() || sanitized_subcategory.empty()) {
        return false;
    }

    const std::string normalized_category = normalize_label(sanitized_category);
    const std::string normalized_subcategory = normalize_label(sanitized_subcategory);
    const std::string language_key = language_storage_key(language);

    const char* sql = R"(
        INSERT INTO category_translation
            (taxonomy_id, language, category, subcategory, normalized_category, normalized_subcategory, updated_at)
        VALUES (?, ?, ?, ?, ?, ?, CURRENT_TIMESTAMP)
        ON CONFLICT(taxonomy_id, language)
        DO UPDATE SET
            category = excluded.category,
            subcategory = excluded.subcategory,
            normalized_category = excluded.normalized_category,
            normalized_subcategory = excluded.normalized_subcategory,
            updated_at = CURRENT_TIMESTAMP;
    )";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to prepare translation upsert: {}", sqlite3_errmsg(db));
        return false;
    }

    sqlite3_bind_int(stmt, 1, taxonomy_id);
    sqlite3_bind_text(stmt, 2, language_key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, sanitized_category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, sanitized_subcategory.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, normalized_category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, normalized_subcategory.c_str(), -1, SQLITE_TRANSIENT);

    const bool success = sqlite3_step(stmt) == SQLITE_DONE;
    if (!success) {
        db_log(spdlog::level::err, "Failed to upsert category translation: {}", sqlite3_errmsg(db));
    }
    sqlite3_finalize(stmt);
    if (!success) {
        return false;
    }

    const ResolvedCategory translated{taxonomy_id, sanitized_category, sanitized_subcategory};
    translation_entries[make_translation_entry_key(taxonomy_id, language)] = translated;
    translation_lookup[make_translation_lookup_key(language,
                                                   normalized_category,
                                                   normalized_subcategory)] = taxonomy_id;
    return true;
}

bool DatabaseManager::insert_or_update_file_with_categorization(
    const std::string &file_name,
    const std::string &file_type,
    const std::string &dir_path,
    const ResolvedCategory &resolved,
    bool used_consistency_hints,
    const std::string &suggested_name,
    bool rename_only,
    bool rename_applied) {
    if (!ensure_path_aliases()) return false;
    SqliteSavepoint write(db);
    if (!write) return false;

    const char *sql = R"(
        INSERT INTO file_categorization
            (file_name, file_type, dir_path, category, subcategory, suggested_name,
             taxonomy_id, categorization_style, rename_only, rename_applied)
        VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9,
            MAX(?10, COALESCE((SELECT MAX(rename_applied) FROM file_categorization
                WHERE file_name IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?1)) AND file_type = ?2
                  AND dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?3))), 0)))
        ON CONFLICT(file_name, file_type, dir_path)
        DO UPDATE SET
            category = excluded.category,
            categorization_policy = '',
            subcategory = excluded.subcategory,
            suggested_name = excluded.suggested_name,
            taxonomy_id = excluded.taxonomy_id,
            categorization_style = excluded.categorization_style,
            rename_only = excluded.rename_only,
            rename_applied = CASE
                WHEN excluded.rename_applied = 1 THEN 1
                ELSE rename_applied
            END,
            timestamp = CURRENT_TIMESTAMP;
    )";

    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        db_log(spdlog::level::err, "SQL prepare error: {}", sqlite3_errmsg(db));
        return false;
    }

    sqlite3_bind_text(stmt, 1, file_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, file_type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, dir_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, resolved.category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, resolved.subcategory.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, suggested_name.c_str(), -1, SQLITE_TRANSIENT);

    if (resolved.taxonomy_id > 0) {
        sqlite3_bind_int(stmt, 7, resolved.taxonomy_id);
    } else {
        sqlite3_bind_null(stmt, 7);
    }
    sqlite3_bind_int(stmt, 8, used_consistency_hints ? 1 : 0);
    sqlite3_bind_int(stmt, 9, rename_only ? 1 : 0);
    sqlite3_bind_int(stmt, 10, rename_applied ? 1 : 0);

    bool success = true;
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        db_log(spdlog::level::err, "SQL error during insert/update: {}", sqlite3_errmsg(db));
        success = false;
    }

    sqlite3_finalize(stmt);

    if (success) {
        auto cleanup = prepare_statement(db,
            "DELETE FROM file_categorization "
            "WHERE file_name IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?1)) AND file_type = ?2 "
            "AND dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?3)) "
            "AND (file_name != ?1 OR dir_path != ?3);");
        if (!cleanup) return false;
        sqlite3_bind_text(cleanup.get(), 1, file_name.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(cleanup.get(), 2, file_type.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(cleanup.get(), 3, dir_path.c_str(), -1, SQLITE_TRANSIENT);
        success = sqlite3_step(cleanup.get()) == SQLITE_DONE;
        if (success && sqlite3_changes(db) > 0) refresh_taxonomy_frequencies();
    }
    if (success && resolved.taxonomy_id > 0) {
        increment_taxonomy_frequency(resolved.taxonomy_id);
    }

    return success && write.commit();
}

std::string DatabaseManager::get_categorization_policy(const std::string& dir_path,
                                                       const std::string& file_name,
                                                       FileType file_type) {
    if (!db) return {};
    ConnectionLock lock(db);
    if (!ensure_path_aliases()) return {};
    auto statement = prepare_statement(db,
        "SELECT categorization_policy FROM file_categorization "
        "WHERE dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?1)) "
        "AND file_name IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?2)) "
        "AND file_type = ?3 ORDER BY timestamp DESC, id DESC LIMIT 1;");
    if (!statement) return {};
    sqlite3_bind_text(statement.get(), 1, dir_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 2, file_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 3, file_type == FileType::File ? "F" : "D", -1, SQLITE_STATIC);
    if (sqlite3_step(statement.get()) != SQLITE_ROW) return {};
    const auto* value = sqlite3_column_text(statement.get(), 0);
    return value ? reinterpret_cast<const char*>(value) : "";
}

bool DatabaseManager::set_categorization_policy(const std::string& dir_path,
                                                const std::string& file_name,
                                                FileType file_type, const std::string& policy) {
    if (!db) return false;
    ConnectionLock lock(db);
    if (!ensure_path_aliases()) return false;
    auto statement = prepare_statement(db,
        "UPDATE file_categorization SET categorization_policy = ?4 "
        "WHERE dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?1)) "
        "AND file_name IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?2)) "
        "AND file_type = ?3;");
    if (!statement) return false;
    sqlite3_bind_text(statement.get(), 1, dir_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 2, file_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 3, file_type == FileType::File ? "F" : "D", -1, SQLITE_STATIC);
    sqlite3_bind_text(statement.get(), 4, policy.c_str(), -1, SQLITE_TRANSIENT);
    return sqlite3_step(statement.get()) == SQLITE_DONE && sqlite3_changes(db) > 0;
}

bool DatabaseManager::insert_or_update_folder_tree_routing(
    const std::string& file_name,
    const std::string& file_type,
    const std::string& dir_path,
    const FolderTreeRoutingRecord& record)
{
    if (!ensure_path_aliases()) {
        return false;
    }

    SqliteSavepoint write(db);
    if (!write) return false;
    const char* sql = R"(
        INSERT INTO folder_tree_routing
            (file_name, file_type, dir_path, destination_root, tree_fingerprint,
             allow_new_folders, semantic_category, semantic_subcategory,
             semantic_target_folder, best_existing_folder, best_existing_score,
             target_folder_relative_path, target_folder_suggested_new, target_folder_exists,
             updated_at)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, CURRENT_TIMESTAMP)
        ON CONFLICT(file_name, file_type, dir_path, destination_root, tree_fingerprint,
                    allow_new_folders, semantic_category, semantic_subcategory)
        DO UPDATE SET
            semantic_target_folder = excluded.semantic_target_folder,
            best_existing_folder = excluded.best_existing_folder,
            best_existing_score = excluded.best_existing_score,
            target_folder_relative_path = excluded.target_folder_relative_path,
            target_folder_suggested_new = excluded.target_folder_suggested_new,
            target_folder_exists = excluded.target_folder_exists,
            updated_at = CURRENT_TIMESTAMP;
    )";

    StatementPtr stmt = prepare_statement(db, sql);
    if (!stmt) {
        db_log(spdlog::level::err, "Failed to prepare folder-tree routing upsert: {}", sqlite3_errmsg(db));
        return false;
    }

    sqlite3_bind_text(stmt.get(), 1, file_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 2, file_type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 3, dir_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 4, record.destination_root.c_str(), -1, SQLITE_TRANSIENT);
    const auto cache_fingerprint = std::string(kRoutingCachePolicy) + record.tree_fingerprint;
    sqlite3_bind_text(stmt.get(), 5, cache_fingerprint.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt.get(), 6, record.allow_new_folders ? 1 : 0);
    sqlite3_bind_text(stmt.get(), 7, record.semantic_category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 8, record.semantic_subcategory.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 9, record.semantic_target_folder.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 10, record.best_existing_folder.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt.get(), 11, record.best_existing_score);
    sqlite3_bind_text(stmt.get(), 12, record.target_folder_relative_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt.get(), 13, record.target_folder_suggested_new ? 1 : 0);
    sqlite3_bind_int(stmt.get(), 14, record.target_folder_exists ? 1 : 0);

    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        db_log(spdlog::level::err, "Failed to upsert folder-tree routing for '{}': {}",
               file_name, sqlite3_errmsg(db));
        return false;
    }

    auto cleanup = prepare_statement(db, R"(
        DELETE FROM folder_tree_routing
        WHERE file_name IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?1)) AND file_type = ?2
          AND dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?3))
          AND destination_root IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?4))
          AND tree_fingerprint = ?5 AND allow_new_folders = ?6
          AND semantic_category = ?7 AND semantic_subcategory = ?8
          AND (file_name != ?1 OR dir_path != ?3 OR destination_root != ?4);
    )");
    if (!cleanup) return false;
    sqlite3_bind_text(cleanup.get(), 1, file_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(cleanup.get(), 2, file_type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(cleanup.get(), 3, dir_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(cleanup.get(), 4, record.destination_root.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(cleanup.get(), 5, cache_fingerprint.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(cleanup.get(), 6, record.allow_new_folders ? 1 : 0);
    sqlite3_bind_text(cleanup.get(), 7, record.semantic_category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(cleanup.get(), 8, record.semantic_subcategory.c_str(), -1, SQLITE_TRANSIENT);
    return sqlite3_step(cleanup.get()) == SQLITE_DONE && write.commit();
}

std::optional<DatabaseManager::FolderTreeRoutingRecord>
DatabaseManager::get_folder_tree_routing(
    const std::string& file_name,
    FileType file_type,
    const std::string& dir_path,
    const std::string& destination_root,
    const std::string& tree_fingerprint,
    bool allow_new_folders,
    const std::string& semantic_category,
    const std::string& semantic_subcategory)
{
    if (!ensure_path_aliases()) {
        return std::nullopt;
    }

    const char* sql = R"(
        SELECT destination_root, tree_fingerprint, allow_new_folders,
               semantic_category, semantic_subcategory, semantic_target_folder,
               best_existing_folder, best_existing_score, target_folder_relative_path,
               target_folder_suggested_new, target_folder_exists
        FROM folder_tree_routing
        WHERE file_name IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?)) AND file_type = ? AND dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?))
          AND destination_root IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?)) AND tree_fingerprint = ?
          AND allow_new_folders = ?
          AND semantic_category = ? AND semantic_subcategory = ?
        ORDER BY updated_at DESC, id DESC LIMIT 1;
    )";

    StatementPtr stmt = prepare_statement(db, sql);
    if (!stmt) {
        db_log(spdlog::level::err, "Failed to prepare folder-tree routing lookup: {}", sqlite3_errmsg(db));
        return std::nullopt;
    }

    const std::string type_label = file_type == FileType::Directory ? "D" : "F";
    sqlite3_bind_text(stmt.get(), 1, file_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 2, type_label.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 3, dir_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 4, destination_root.c_str(), -1, SQLITE_TRANSIENT);
    const auto cache_fingerprint = std::string(kRoutingCachePolicy) + tree_fingerprint;
    sqlite3_bind_text(stmt.get(), 5, cache_fingerprint.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt.get(), 6, allow_new_folders ? 1 : 0);
    sqlite3_bind_text(stmt.get(), 7, semantic_category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 8, semantic_subcategory.c_str(), -1, SQLITE_TRANSIENT);

    if (sqlite3_step(stmt.get()) != SQLITE_ROW) {
        return std::nullopt;
    }

    auto text_at = [raw = stmt.get()](int column) -> std::string {
        const char* text = reinterpret_cast<const char*>(sqlite3_column_text(raw, column));
        return text ? text : "";
    };

    FolderTreeRoutingRecord record;
    record.destination_root = text_at(0);
    record.tree_fingerprint = tree_fingerprint;
    record.allow_new_folders = sqlite3_column_int(stmt.get(), 2) != 0;
    record.semantic_category = text_at(3);
    record.semantic_subcategory = text_at(4);
    record.semantic_target_folder = text_at(5);
    record.best_existing_folder = text_at(6);
    record.best_existing_score = sqlite3_column_int(stmt.get(), 7);
    record.target_folder_relative_path = text_at(8);
    record.target_folder_suggested_new = sqlite3_column_int(stmt.get(), 9) != 0;
    record.target_folder_exists = sqlite3_column_int(stmt.get(), 10) != 0;
    return record;
}

bool DatabaseManager::record_file_rename(const std::string& directory,
                                         const std::string& original_name,
                                         FileType type,
                                         const std::string& final_name,
                                         const ResolvedCategory& category,
                                         bool used_hints,
                                         bool rename_only)
{
    SqliteSavepoint write(db);
    if (!write || !remove_file_categorization(directory, original_name, type)) {
        return false;
    }
    const auto label = type == FileType::Directory ? "D" : "F";
    return insert_or_update_file_with_categorization(final_name, label, directory, category,
                                                     used_hints, final_name, rename_only, true) &&
           write.commit();
}

bool DatabaseManager::remove_file_categorization(const std::string& dir_path,
                                                 const std::string& file_name,
                                                 const FileType file_type) {
    if (!ensure_path_aliases()) return false;
    SqliteSavepoint write(db);
    if (!write) return false;
    const std::string type = file_type == FileType::File ? "F" : "D";
    const char* categorization_sql =
        "DELETE FROM file_categorization "
        "WHERE dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?1)) "
        "AND file_name IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?2)) "
        "AND file_type = ?3;";
    const char* routing_sql =
        "DELETE FROM folder_tree_routing "
        "WHERE dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?1)) "
        "AND file_name IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?2)) "
        "AND file_type = ?3;";
    if (!delete_cache_rows(db, categorization_sql, {dir_path, file_name, type}) ||
        !delete_cache_rows(db, routing_sql, {dir_path, file_name, type}) || !write.commit()) return false;
    cached_results.clear();
    return true;
}

bool DatabaseManager::clear_directory_categorizations(const std::string& dir_path, bool recursive) {
    if (!ensure_path_aliases()) return false;
    SqliteSavepoint write(db);
    if (!write) return false;
    const char* categorization_sql = recursive
        ? "DELETE FROM file_categorization WHERE aifs_path_within(dir_path, ?1, 1);"
        : "DELETE FROM file_categorization WHERE dir_path IN "
          "(SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?1));";
    const char* routing_sql = recursive
        ? "DELETE FROM folder_tree_routing WHERE aifs_path_within(dir_path, ?1, 1);"
        : "DELETE FROM folder_tree_routing WHERE dir_path IN "
          "(SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?1));";
    if (!delete_cache_rows(db, categorization_sql, {dir_path}) ||
        !delete_cache_rows(db, routing_sql, {dir_path}) ||
        !content_analysis_cache().clear_directory(dir_path, recursive) || !write.commit()) return false;
    cached_results.clear();
    return true;
}

bool DatabaseManager::clear_all_categorizations(bool clear_taxonomy)
{
    if (!db) {
        return false;
    }
    SqliteSavepoint write(db);
    if (!write) return false;

    char* error_msg = nullptr;
    const char* delete_sql = clear_taxonomy
        ? "DELETE FROM content_analysis_cache;"
          "DELETE FROM folder_tree_routing;"
          "DELETE FROM category_translation;"
          "DELETE FROM category_alias;"
          "DELETE FROM file_categorization;"
          "DELETE FROM category_taxonomy;"
        : "DELETE FROM content_analysis_cache;"
          "DELETE FROM folder_tree_routing;"
          "DELETE FROM file_categorization;";
    if (sqlite3_exec(db, delete_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err,
               clear_taxonomy
                   ? "Failed to clear cached categorizations and taxonomy: {}"
                   : "Failed to clear cached categorizations: {}",
               error_msg ? error_msg : sqlite3_errmsg(db));
        if (error_msg) {
            sqlite3_free(error_msg);
        }
        return false;
    }

    const char* reset_sequence_sql = clear_taxonomy
        ? "DELETE FROM sqlite_sequence WHERE name IN ('file_categorization', 'category_taxonomy', 'folder_tree_routing');"
        : "DELETE FROM sqlite_sequence WHERE name IN ('file_categorization', 'folder_tree_routing');";
    if (sqlite3_exec(db, reset_sequence_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::err,
               clear_taxonomy
                   ? "Failed to reset categorization cache/taxonomy sequence: {}"
                   : "Failed to reset categorization cache sequence: {}",
               error_msg ? error_msg : sqlite3_errmsg(db));
        if (error_msg) {
            sqlite3_free(error_msg);
            error_msg = nullptr;
        }
        return false;
    }

    if (!write.commit()) return false;
    path_aliases_ready_ = false;
    const char* vacuum_sql = "VACUUM;";
    if (sqlite3_exec(db, vacuum_sql, nullptr, nullptr, &error_msg) != SQLITE_OK) {
        db_log(spdlog::level::warn,
               "Failed to vacuum categorization cache after clear: {}",
               error_msg ? error_msg : sqlite3_errmsg(db));
        if (error_msg) {
            sqlite3_free(error_msg);
        }
    }

    cached_results.clear();
    if (clear_taxonomy) {
        taxonomy_entries.clear();
        canonical_lookup.clear();
        alias_lookup.clear();
        taxonomy_index.clear();
        translation_entries.clear();
        translation_lookup.clear();
    }
    return true;
}

bool DatabaseManager::has_categorization_style_conflict(const std::string& dir_path,
                                                        bool desired_style,
                                                        bool recursive) const {
    if (!ensure_path_aliases()) {
        return false;
    }

    const char* sql = recursive
        ? "SELECT 1 FROM file_categorization WHERE aifs_path_within(dir_path, ?1, 1) "
          "AND IFNULL(categorization_style, 0) != ?2 LIMIT 1;"
        : "SELECT 1 FROM file_categorization WHERE dir_path IN "
          "(SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?1)) "
          "AND IFNULL(categorization_style, 0) != ?2 LIMIT 1;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        db_log(spdlog::level::warn, "Failed to prepare cached style conflict query: {}", sqlite3_errmsg(db));
        return false;
    }

    sqlite3_bind_text(stmt, 1, dir_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, desired_style ? 1 : 0);

    const bool conflict = sqlite3_step(stmt) == SQLITE_ROW;
    sqlite3_finalize(stmt);
    return conflict;
}

std::optional<bool> DatabaseManager::get_directory_categorization_style(const std::string& dir_path) const {
    if (!ensure_path_aliases()) {
        return std::nullopt;
    }

    const char* sql =
        "SELECT categorization_style FROM file_categorization WHERE dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?)) LIMIT 1;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        db_log(spdlog::level::warn, "Failed to prepare cached style query: {}", sqlite3_errmsg(db));
        return std::nullopt;
    }
    sqlite3_bind_text(stmt, 1, dir_path.c_str(), -1, SQLITE_TRANSIENT);

    std::optional<bool> result;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        // If the column exists but is NULL (older rows), treat as "false" (refined) to compare
        // against the user's current preference.
        result = (sqlite3_column_type(stmt, 0) != SQLITE_NULL)
                     ? (sqlite3_column_int(stmt, 0) != 0)
                     : false;
    }
    sqlite3_finalize(stmt);
    return result;
}

std::vector<CategorizedFile>
DatabaseManager::remove_empty_categorizations(const std::string& dir_path) {
    std::vector<CategorizedFile> removed;
    if (!ensure_path_aliases()) {
        return removed;
    }
    SqliteSavepoint write(db);
    if (!write) return {};

    const char* sql = R"(
        SELECT file_name, file_type, IFNULL(category, ''), IFNULL(subcategory, ''), taxonomy_id, id, dir_path
        FROM file_categorization
        WHERE dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?))
          AND (category IS NULL OR TRIM(category) = '' OR subcategory IS NULL OR TRIM(subcategory) = '')
          AND (suggested_name IS NULL OR TRIM(suggested_name) = '')
          AND IFNULL(rename_only, 0) = 0;
    )";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to prepare empty categorization query: {}", sqlite3_errmsg(db));
        return removed;
    }

    if (sqlite3_bind_text(stmt, 1, dir_path.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to bind directory path for empty categorization query: {}", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return removed;
    }

    std::vector<sqlite3_int64> empty_ids;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char* name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        const char* type = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        const char* category = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
        const char* subcategory = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));

        std::string file_name = name ? name : "";
        std::string type_str = type ? type : "";
        FileType entry_type = (type_str == "D") ? FileType::Directory : FileType::File;

        int taxonomy_id = 0;
        if (sqlite3_column_type(stmt, 4) != SQLITE_NULL) {
            taxonomy_id = sqlite3_column_int(stmt, 4);
        }

        empty_ids.push_back(sqlite3_column_int64(stmt, 5));
        const char* stored_directory = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
        removed.push_back({stored_directory ? stored_directory : dir_path,
                           file_name,
                           entry_type,
                           category ? category : "",
                           subcategory ? subcategory : "",
                           taxonomy_id});
    }

    sqlite3_finalize(stmt);
    // Delete only the empty rows: older caches can also contain a valid equivalent spelling.
    auto cleanup = prepare_statement(db, "DELETE FROM file_categorization WHERE id = ?;");
    if (!cleanup) return {};
    for (const auto id : empty_ids) {
        sqlite3_bind_int64(cleanup.get(), 1, id);
        if (sqlite3_step(cleanup.get()) != SQLITE_DONE) return {};
        sqlite3_reset(cleanup.get());
    }
    for (const auto& entry : removed) {
        if (!get_categorized_file(entry.file_path, entry.file_name, entry.type)) {
            if (!remove_file_categorization(entry.file_path, entry.file_name, entry.type)) return {};
        }
    }
    return write.commit() ? removed : std::vector<CategorizedFile>{};
}

void DatabaseManager::increment_taxonomy_frequency(int taxonomy_id) {
    if (!db || taxonomy_id <= 0) return;

    const char *sql =
        "UPDATE category_taxonomy "
        "SET frequency = (SELECT COUNT(*) FROM file_categorization WHERE taxonomy_id = ?) "
        "WHERE id = ?;";
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to prepare frequency update: {}", sqlite3_errmsg(db));
        return;
    }

    sqlite3_bind_int(stmt, 1, taxonomy_id);
    sqlite3_bind_int(stmt, 2, taxonomy_id);
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        db_log(spdlog::level::err, "Failed to increment taxonomy frequency: {}", sqlite3_errmsg(db));
    }
    sqlite3_finalize(stmt);
}

std::vector<CategorizedFile>
DatabaseManager::get_categorized_files(const std::string &directory_path) {
    std::vector<CategorizedFile> categorized_files;
    if (!ensure_path_aliases()) return categorized_files;

    const char *sql =
        "SELECT dir_path, file_name, file_type, category, subcategory, suggested_name, taxonomy_id, "
        "categorization_style, rename_only, rename_applied "
        "FROM file_categorization WHERE dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?)) "
        "ORDER BY timestamp DESC, id DESC;";
    StatementPtr stmt = prepare_statement(db, sql);
    if (!stmt) {
        return categorized_files;
    }

    if (sqlite3_bind_text(stmt.get(), 1, directory_path.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to bind directory_path: {}", sqlite3_errmsg(db));
        return categorized_files;
    }

    return read_cached_entries(stmt.get());
}

std::vector<CategorizedFile>
DatabaseManager::get_categorized_files_recursive(const std::string& directory_path) {
    std::vector<CategorizedFile> categorized_files;
    if (!ensure_path_aliases()) {
        return categorized_files;
    }

    const char* sql =
        "SELECT dir_path, file_name, file_type, category, subcategory, suggested_name, taxonomy_id, "
        "categorization_style, rename_only, rename_applied "
        "FROM file_categorization "
        "WHERE aifs_path_within(dir_path, ?, 1) ORDER BY timestamp DESC, id DESC;";
    StatementPtr stmt = prepare_statement(db, sql);
    if (!stmt) {
        return categorized_files;
    }

    if (sqlite3_bind_text(stmt.get(), 1, directory_path.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK) {
        db_log(spdlog::level::err, "Failed to bind directory_path: {}", sqlite3_errmsg(db));
        return categorized_files;
    }

    return read_cached_entries(stmt.get());
}

std::optional<CategorizedFile>
DatabaseManager::get_categorized_file(const std::string& dir_path,
                                      const std::string& file_name,
                                      FileType file_type) {
    if (!db) return std::nullopt;
    ConnectionLock lock(db);
    if (!ensure_path_aliases()) return std::nullopt;

    const char* sql =
        "SELECT f.dir_path, f.file_name, f.file_type, f.category, f.subcategory, f.suggested_name, "
        "f.taxonomy_id, f.categorization_style, f.rename_only, f.rename_applied "
        "FROM file_categorization AS f "
        "JOIN temp.aifs_path_alias AS d ON d.path = f.dir_path "
        "JOIN temp.aifs_path_alias AS n ON n.path = f.file_name "
        "WHERE d.comparison_key = ?1 AND n.comparison_key = ?2 AND f.file_type = ?3 "
        "ORDER BY f.timestamp DESC, f.id DESC;";
    if (!categorized_file_statement_ &&
        sqlite3_prepare_v2(db, sql, -1, &categorized_file_statement_, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    StatementReset reset(categorized_file_statement_);
    const auto directory_key = path_comparison_key(dir_path);
    const auto name_key = path_comparison_key(file_name);
    const char* type = file_type == FileType::File ? "F" : "D";
    if (sqlite3_bind_text(categorized_file_statement_, 1, directory_key.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_text(categorized_file_statement_, 2, name_key.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_text(categorized_file_statement_, 3, type, -1, SQLITE_STATIC) != SQLITE_OK) {
        return std::nullopt;
    }

    std::optional<CategorizedFile> result;
    while (sqlite3_step(categorized_file_statement_) == SQLITE_ROW) {
        if (auto entry = build_categorized_entry(categorized_file_statement_)) {
            if (!result) result = std::move(entry);
            else result->rename_applied |= entry->rename_applied;
        }
    }
    return result;
}

std::vector<std::string>
DatabaseManager::get_categorization_from_db(const std::string& dir_path,
                                            const std::string& file_name,
                                            FileType file_type) {
    std::vector<std::string> categorization;
    if (!ensure_path_aliases()) return categorization;

    const char *sql =
        "SELECT category, subcategory FROM file_categorization "
        "WHERE dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?)) AND file_name IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?)) AND file_type = ? "
        "ORDER BY timestamp DESC, id DESC LIMIT 1;";
    sqlite3_stmt *stmtcat = nullptr;

    if (sqlite3_prepare_v2(db, sql, -1, &stmtcat, nullptr) != SQLITE_OK) {
        return categorization;
    }

    if (sqlite3_bind_text(stmtcat, 1, dir_path.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK) {
        sqlite3_finalize(stmtcat);
        return categorization;
    }

    std::string file_type_str = (file_type == FileType::File) ? "F" : "D";
    if (sqlite3_bind_text(stmtcat, 2, file_name.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK) {
        sqlite3_finalize(stmtcat);
        return categorization;
    }
    if (sqlite3_bind_text(stmtcat, 3, file_type_str.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK) {
        sqlite3_finalize(stmtcat);
        return categorization;
    }

    if (sqlite3_step(stmtcat) == SQLITE_ROW) {
        const char *category = reinterpret_cast<const char *>(sqlite3_column_text(stmtcat, 0));
        const char *subcategory = reinterpret_cast<const char *>(sqlite3_column_text(stmtcat, 1));
        categorization.emplace_back(category ? category : "");
        categorization.emplace_back(subcategory ? subcategory : "");
    }

    sqlite3_finalize(stmtcat);
    return categorization;
}

bool DatabaseManager::is_file_already_categorized(const std::string &file_name) {
    if (!ensure_path_aliases()) return false;

    const char *sql = "SELECT 1 FROM file_categorization WHERE file_name IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?)) LIMIT 1;";
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }

    sqlite3_bind_text(stmt, 1, file_name.c_str(), -1, SQLITE_TRANSIENT);
    bool exists = sqlite3_step(stmt) == SQLITE_ROW;
    sqlite3_finalize(stmt);
    return exists;
}

std::vector<std::string> DatabaseManager::get_dir_contents_from_db(const std::string &dir_path) {
    std::vector<std::string> results;
    if (!ensure_path_aliases()) return results;

    const char *sql = "SELECT file_name FROM file_categorization WHERE dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?));";
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return results;
    }

    sqlite3_bind_text(stmt, 1, dir_path.c_str(), -1, SQLITE_TRANSIENT);
    std::unordered_set<std::string> seen;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
        const std::string stored_name = name ? name : "";
        if (seen.insert(path_comparison_key(stored_name)).second) results.push_back(stored_name);
    }
    sqlite3_finalize(stmt);
    return results;
}

std::vector<std::pair<std::string, std::string>> DatabaseManager::get_taxonomy_snapshot(
    std::size_t max_entries,
    CategoryLanguage language) const
{
    std::vector<std::pair<std::string, std::string>> snapshot;
    if (max_entries == 0) {
        max_entries = taxonomy_entries.size();
    }
    snapshot.reserve(std::min(max_entries, taxonomy_entries.size()));
    for (const auto& entry : taxonomy_entries) {
        if (snapshot.size() >= max_entries) {
            break;
        }
        ResolvedCategory resolved{entry.id, entry.category, entry.subcategory};
        const ResolvedCategory localized = localize_category(resolved, language);
        snapshot.emplace_back(localized.category, localized.subcategory);
    }
    return snapshot;
}

bool DatabaseManager::is_duplicate_category(
    const std::vector<std::pair<std::string, std::string>>& results,
    const std::pair<std::string, std::string>& candidate)
{
    return std::any_of(results.begin(), results.end(), [&candidate](const auto& existing) {
        return existing.first == candidate.first && existing.second == candidate.second;
    });
}

std::optional<std::pair<std::string, std::string>> DatabaseManager::build_recent_category_candidate(
    const char* file_name_text,
    const char* category_text,
    const char* subcategory_text,
    const std::string& normalized_extension,
    bool has_extension) const
{
    std::string file_name = file_name_text ? file_name_text : "";
    if (file_name.empty()) {
        return std::nullopt;
    }

    const std::string candidate_extension = extract_extension_lower(file_name);
    if (has_extension) {
        if (candidate_extension != normalized_extension) {
            return std::nullopt;
        }
    } else if (!candidate_extension.empty()) {
        return std::nullopt;
    }

    std::string category = category_text ? category_text : "";
    if (category.empty()) {
        return std::nullopt;
    }

    std::string subcategory = subcategory_text ? subcategory_text : "";
    return std::make_pair(std::move(category), std::move(subcategory));
}

std::vector<std::pair<std::string, std::string>>
DatabaseManager::get_recent_categories_for_extension(const std::string& extension,
                                                     FileType file_type,
                                                     std::size_t limit) const
{
    std::vector<std::pair<std::string, std::string>> results;
    if (!db || limit == 0) {
        return results;
    }

    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT file_name, category, subcategory FROM file_categorization "
        "WHERE file_type = ? ORDER BY timestamp DESC LIMIT ?";

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        db_log(spdlog::level::warn,
               "Failed to prepare recent category lookup: {}",
               sqlite3_errmsg(db));
        return results;
    }

    const std::string type_code(1, file_type == FileType::File ? 'F' : 'D');
    sqlite3_bind_text(stmt, 1, type_code.c_str(), -1, SQLITE_TRANSIENT);
    const std::size_t fetch_limit = std::max<std::size_t>(limit * 5, limit);
    sqlite3_bind_int(stmt, 2, static_cast<int>(fetch_limit));

    const std::string normalized_extension = to_lower_copy(extension);
    const bool has_extension = !normalized_extension.empty();

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char* file_name_text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        const char* category_text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        const char* subcategory_text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));

        const auto candidate = build_recent_category_candidate(file_name_text,
                                                               category_text,
                                                               subcategory_text,
                                                               normalized_extension,
                                                               has_extension);
        if (!candidate.has_value()) {
            continue;
        }
        if (is_duplicate_category(results, *candidate)) {
            continue;
        }

        results.push_back(*candidate);
        if (results.size() >= limit) {
            break;
        }
    }

    sqlite3_finalize(stmt);
    return results;
}

std::string DatabaseManager::get_cached_category(const std::string &file_name) {
    auto iter = cached_results.find(file_name);
    if (iter != cached_results.end()) {
        return iter->second;
    }
    return {};
}

void DatabaseManager::load_cache() {
    cached_results.clear();
}

bool DatabaseManager::file_exists_in_db(const std::string &file_name, const std::string &file_path) {
    if (!ensure_path_aliases()) return false;

    const char *sql =
        "SELECT 1 FROM file_categorization WHERE file_name IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?)) AND dir_path IN (SELECT path FROM temp.aifs_path_alias WHERE comparison_key = aifs_path_key(?)) LIMIT 1;";
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }

    sqlite3_bind_text(stmt, 1, file_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, file_path.c_str(), -1, SQLITE_TRANSIENT);
    bool exists = sqlite3_step(stmt) == SQLITE_ROW;
    sqlite3_finalize(stmt);
    return exists;
}

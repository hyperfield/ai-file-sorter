#pragma once

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <optional>
#include <string>
#include <vector>

#include <sqlite3.h>

/**
 * @brief Persistent store for user-applied rename and categorization review history.
 */
class ReviewHistoryStore {
public:
    /**
     * @brief Type of operation recorded for an applied review entry.
     */
    enum class Operation {
        Rename,
        Categorize,
        RenameAndCategorize
    };

    /**
     * @brief One applied rename/categorization history row.
     */
    struct Entry {
        long long id{0};
        std::string created_at_utc;
        std::string provider_id;
        Operation operation{Operation::Categorize};
        std::string source_path;
        std::string destination_path;
        std::string original_file_name;
        std::string final_file_name;
        std::string category;
        std::string subcategory;
        std::string file_description;
        std::uintmax_t size_bytes{0};
        std::time_t mtime{0};
        std::string stable_identity;
        std::string revision_token;
        std::vector<std::string> created_directories;
        bool undone{false};
        std::string undone_at_utc;
        std::string session_id;
        std::string file_proof;
        bool restoring{false};
    };

    /**
     * @brief Opens or creates the review history database below the config directory.
     * @param verify_contents Whether local undo should record and compare file contents.
     * @param config_dir Directory where app-owned persistent data is stored.
     */
    explicit ReviewHistoryStore(std::string config_dir, bool verify_contents = false);
    /**
     * @brief Closes the database connection.
     */
    ~ReviewHistoryStore();

    ReviewHistoryStore(const ReviewHistoryStore&) = delete;
    ReviewHistoryStore& operator=(const ReviewHistoryStore&) = delete;

    /**
     * @brief Returns whether the backing database opened and initialized successfully.
     * @return True when the store can be used.
     */
    bool is_open() const;

    /** @brief Return whether this history uses full content verification. */
    bool verify_contents() const { return verify_contents_; }

    /**
     * @brief Apply a change to the undo verification preference.
     * @param enabled True to enable content hashing.
     */
    void set_verify_contents(bool enabled) { verify_contents_ = enabled; }
    /**
     * @brief Records a successfully applied review operation.
     * @param entry Entry to persist. The id and timestamps are assigned by the store.
     * @param error Optional output for failure details.
     * @return The new history row id, or std::nullopt on failure.
     */
    std::optional<long long> record_entry(const Entry& entry, std::string* error = nullptr);
    /**
     * @brief Returns history entries, newest first.
     * @param limit Maximum rows to return. Zero means no limit.
     * @return Matching history entries.
     */
    std::vector<Entry> entries(std::size_t limit = 0) const;
    /**
     * @brief Searches history entries by filename, category, description, or path.
     * @param query User search text.
     * @param limit Maximum rows to return. Zero means no limit.
     * @return Matching history entries, newest first.
     */
    std::vector<Entry> search_entries(const std::string& query, std::size_t limit = 0) const;
    /**
     * @brief Looks up one history entry by id.
     * @param id History row id.
     * @return Entry when found.
     */
    std::optional<Entry> entry_by_id(long long id) const;
    /**
     * @brief Marks a history entry as undone.
     * @param id History row id.
     * @param error Optional output for failure details.
     * @return True when the row was updated.
     */
    bool mark_undone(long long id, std::string* error = nullptr);

    /**
     * @brief Reserve a pending operation before a restore or release a failed attempt.
     * @param id Persistent operation id.
     * @param restoring True to claim the operation, false to release it.
     * @return Whether the expected state changed.
     */
    bool set_restoring(long long id, bool restoring);

    /**
     * @brief Converts an operation to its stable storage key.
     * @param operation Operation value.
     * @return Stable string stored in the database.
     */
    static std::string operation_to_string(Operation operation);
    /**
     * @brief Converts a stable storage key to an operation value.
     * @param value Stored operation key.
     * @return Parsed operation value.
     */
    static Operation operation_from_string(const std::string& value);

private:
    /**
     * @brief Creates or migrates the SQLite schema used by the store.
     * @param error Optional output for failure details.
     * @return True when schema initialization succeeds.
     */
    bool initialize_schema(std::string* error);

    bool verify_contents_{false};
    sqlite3* db_{nullptr};
    std::string config_dir_;
    std::string db_file_;
};

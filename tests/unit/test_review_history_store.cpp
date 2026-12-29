#include <catch2/catch_test_macros.hpp>

#include "ReviewHistoryStore.hpp"
#include "ReviewUndo.hpp"
#include "LocalFsProvider.hpp"
#include "UndoManager.hpp"

#include <chrono>
#include <fstream>
#include "TestHelpers.hpp"

TEST_CASE("ReviewHistoryStore persists, searches, and marks history entries undone")
{
    TempDir config_dir;
    ReviewHistoryStore store(config_dir.path().string());
    REQUIRE(store.is_open());

    ReviewHistoryStore::Entry entry;
    entry.provider_id = "local_fs";
    entry.operation = ReviewHistoryStore::Operation::RenameAndCategorize;
    entry.source_path = "/inbox/scan001.jpg";
    entry.destination_path = "/photos/Family/lake_picnic.jpg";
    entry.original_file_name = "scan001.jpg";
    entry.final_file_name = "lake_picnic.jpg";
    entry.category = "Photos";
    entry.subcategory = "Family";
    entry.file_description = "Sunny picnic near the lake.";
    entry.size_bytes = 12;
    entry.mtime = 42;
    entry.stable_identity = "identity";
    entry.revision_token = "12:42";
    entry.created_directories = {"/photos", "/photos/Family"};

    std::string error;
    const auto id = store.record_entry(entry, &error);
    REQUIRE(id.has_value());
    CHECK(error.empty());

    const auto by_filename = store.search_entries("lake_picnic");
    REQUIRE(by_filename.size() == 1);
    CHECK(by_filename.front().id == *id);
    CHECK(by_filename.front().operation == ReviewHistoryStore::Operation::RenameAndCategorize);
    CHECK(by_filename.front().file_description == entry.file_description);
    CHECK(by_filename.front().created_directories == entry.created_directories);

    const auto by_category = store.search_entries("family");
    REQUIRE(by_category.size() == 1);
    CHECK(by_category.front().id == *id);

    const auto by_description = store.search_entries("picnic");
    REQUIRE(by_description.size() == 1);
    CHECK(by_description.front().id == *id);

    REQUIRE(store.mark_undone(*id, &error));
    const auto reloaded_entry = store.entry_by_id(*id);
    REQUIRE(reloaded_entry.has_value());
    CHECK(reloaded_entry->undone);
    CHECK_FALSE(reloaded_entry->undone_at_utc.empty());

    ReviewHistoryStore reloaded(config_dir.path().string());
    REQUIRE(reloaded.is_open());
    const auto all_entries = reloaded.entries();
    REQUIRE(all_entries.size() == 1);
    CHECK(all_entries.front().id == *id);
    CHECK(all_entries.front().undone);
    CHECK(all_entries.front().created_directories == entry.created_directories);
}

namespace {

/** @brief Record a successful local move with evidence for the undo tests. */
ReviewHistoryStore::Entry applied_move(ReviewHistoryStore& store,
                                       const std::filesystem::path& source,
                                       const std::filesystem::path& destination,
                                       const std::string& session)
{
    LocalFsProvider provider;
    ReviewHistoryStore::Entry entry;
    entry.source_path = source.string();
    entry.destination_path = destination.string();
    entry.provider_id = provider.id();
    entry.session_id = session;
    const auto result = provider.move_entry(entry.source_path, entry.destination_path);
    REQUIRE(result.success);
    entry.size_bytes = result.metadata.size_bytes;
    entry.mtime = result.metadata.mtime;
    entry.stable_identity = result.metadata.stable_identity;
    entry.revision_token = result.metadata.revision_token;
    entry.file_proof = ReviewUndo::fingerprint(entry, store.verify_contents());
    const auto id = store.record_entry(entry);
    REQUIRE(id);
    entry.id = *id;
    return entry;
}

/** @brief Build the linked JSON representation used by the last-run action. */
UndoManager::Entry plan_item(const ReviewHistoryStore::Entry& entry)
{
    return {entry.source_path, entry.destination_path, entry.size_bytes, entry.mtime,
            entry.stable_identity, entry.revision_token, entry.created_directories, entry.id};
}

} // namespace

TEST_CASE("Historical undo verifies independent operations after restart", "[undo-runs]")
{
    TempDir dir;
    const auto base = dir.path();
    const auto source = base / "a.txt";
    const auto target = base / "b.txt";
    std::ofstream(source) << "old";
    long long id = 0;
    {
        ReviewHistoryStore store(base.string(), true);
        const auto first = applied_move(store, source, target, "first");
        REQUIRE_FALSE(first.file_proof.empty());
        id = first.id;
        std::ofstream(base / "other.txt") << "another";
        applied_move(store, base / "other.txt", base / "later.txt", "second");
    }

    ReviewHistoryStore store(base.string(), true);
    const auto entry = store.entry_by_id(id);
    REQUIRE(entry);
    REQUIRE(entry->session_id == "first");
    LocalFsProvider provider;
    const auto scope = ReviewUndo::Scope::Historical;
    QString message;
    REQUIRE(ReviewUndo::check(*entry, &provider, &store, scope).isEmpty());

    SECTION("independent later sessions remain applied") {
        REQUIRE(ReviewUndo::restore(*entry, &provider, &store, scope, message));
        CHECK(store.entry_by_id(id)->undone);
        CHECK(std::filesystem::exists(source));
        CHECK(std::filesystem::exists(base / "later.txt"));
        CHECK_FALSE(ReviewUndo::restore(*entry, &provider, &store, scope, message));
    }
    SECTION("same size and timestamp with changed contents is blocked") {
        const auto timestamp = std::filesystem::last_write_time(target);
        std::ofstream(target) << "new";
        std::filesystem::last_write_time(target, timestamp);
        CHECK_FALSE(ReviewUndo::restore(*entry, &provider, &store, scope, message));
        CHECK_FALSE(std::filesystem::exists(source));
        CHECK_FALSE(store.entry_by_id(id)->undone);
    }
    SECTION("identical replacement at the same path is blocked") {
        std::filesystem::rename(target, base / "kept.txt");
        std::filesystem::copy_file(base / "kept.txt", target);
        std::filesystem::last_write_time(target, std::filesystem::last_write_time(base / "kept.txt"));
        CHECK_FALSE(ReviewUndo::restore(*entry, &provider, &store, scope, message));
        CHECK_FALSE(std::filesystem::exists(source));
    }
    SECTION("a later move reserves the original path even when it is free again") {
        std::ofstream(source) << "other";
        applied_move(store, source, base / "later-again.txt", "third");
        CHECK_FALSE(ReviewUndo::restore(*entry, &provider, &store, scope, message));
        CHECK_FALSE(message.isEmpty());
        CHECK(std::filesystem::exists(target));
    }
    SECTION("unverifiable history and unavailable providers are blocked") {
        auto legacy = *entry;
        legacy.file_proof.clear();
        CHECK_FALSE(ReviewUndo::restore(legacy, &provider, &store, scope, message));
        CHECK_FALSE(ReviewUndo::restore(*entry, nullptr, &store, scope, message));
        CHECK(std::filesystem::exists(target));
    }
    SECTION("a file created after preview is never overwritten") {
        std::ofstream(source) << "occupied";
        CHECK_FALSE(ReviewUndo::restore(*entry, &provider, &store, scope, message));
        CHECK(std::filesystem::file_size(source) == std::string("occupied").size());
        CHECK(std::filesystem::exists(target));
    }
    SECTION("reapplying a completed run never moves a replacement") {
        REQUIRE(ReviewUndo::restore(*entry, &provider, &store, scope, message));
        std::filesystem::rename(source, target);
        auto replay = *entry;
        REQUIRE_FALSE(ReviewUndo::restore(replay, &provider, &store, scope, message));
        CHECK(std::filesystem::exists(target));
    }
    SECTION("an interrupted or concurrent restore cannot be replayed") {
        REQUIRE(store.set_restoring(id, true));
        CHECK_FALSE(ReviewUndo::restore(*entry, &provider, &store, scope, message));
        CHECK(std::filesystem::exists(target));
    }
}

TEST_CASE("Partial undo retries only blocked operations across entry points", "[undo-runs]")
{
    TempDir dir;
    const auto base = dir.path();
    ReviewHistoryStore store(base.string());
    LocalFsProvider provider;
    std::ofstream(base / "a") << "a";
    std::ofstream(base / "b") << "b";
    const auto first = applied_move(store, base / "a", base / "x", "run");
    const auto second = applied_move(store, base / "b", base / "y", "run");
    UndoManager manager((base / "undo").string(), nullptr, &store);
    REQUIRE(manager.save_plan(base.string(), provider.id(), {plan_item(first), plan_item(second)}, nullptr));
    const auto plan = manager.latest_plan_path();
    REQUIRE(plan);
    std::ofstream(base / "a") << "occupied";
    const auto partial = manager.undo_plan(*plan);
    CHECK(partial.restored == 1);
    CHECK(partial.skipped == 1);
    CHECK_FALSE(store.entry_by_id(first.id)->undone);
    CHECK(store.entry_by_id(second.id)->undone);
    REQUIRE(manager.latest_plan_path());
    REQUIRE(std::filesystem::remove(base / "a"));

    SECTION("retry through last run") {
        const auto retry = manager.undo_plan(*plan);
        CHECK(retry.restored == 1);
        CHECK(retry.skipped == 0);
    }
    SECTION("retry through session history") {
        QString detail;
        REQUIRE(ReviewUndo::restore(first, &provider, &store, ReviewUndo::Scope::Historical, detail));
    }
    CHECK_FALSE(manager.latest_plan_path());
    CHECK(std::filesystem::exists(base / "a"));
    CHECK(std::filesystem::exists(base / "b"));
    CHECK(store.entry_by_id(first.id)->undone);
}

TEST_CASE("Historical undo leaves whole folders untouched", "[undo-runs]")
{
    TempDir dir;
    const auto base = dir.path();
    ReviewHistoryStore store(base.string());
    LocalFsProvider provider;
    std::filesystem::create_directory(base / "original");
    const auto moved = applied_move(store, base / "original", base / "sorted", "run");
    std::ofstream(base / "sorted" / "added") << "later";
    QString detail;
    CHECK_FALSE(ReviewUndo::restore(moved, &provider, &store, ReviewUndo::Scope::Historical, detail));
    CHECK(std::filesystem::exists(base / "sorted" / "added"));
}

TEST_CASE("Undo reads file contents only when recorded and requested", "[undo-runs]")
{
    TempDir temp;
    const auto base = temp.path();
    ReviewHistoryStore history(base.string());
    LocalFsProvider provider;
    const auto original = base / "original.txt";
    const auto sorted = base / "sorted.txt";
    std::ofstream(original) << "abc";
    REQUIRE_FALSE(history.verify_contents());
    const auto move = applied_move(history, original, sorted, "run");
    const auto metadata = move.file_proof;
    REQUIRE_FALSE(metadata.empty());
    const auto full = ReviewUndo::fingerprint(move, true);
    REQUIRE(full.size() > metadata.size());
    const auto scope = ReviewUndo::Scope::Historical;
    auto recorded = move;

    SECTION("the default ignores content-only edits but still checks identity") {
        const auto timestamp = std::filesystem::last_write_time(sorted);
        std::ofstream(sorted) << "xyz";
        std::filesystem::last_write_time(sorted, timestamp);
        CHECK(ReviewUndo::fingerprint(move) == metadata);
        CHECK(ReviewUndo::fingerprint(move, true) != full);
        CHECK(ReviewUndo::check(move, &provider, &history, scope).isEmpty());
        recorded.file_proof = full;
        CHECK(ReviewUndo::check(recorded, &provider, &history, scope).isEmpty());
        history.set_verify_contents(true);
        CHECK_FALSE(ReviewUndo::check(recorded, &provider, &history, scope).isEmpty());
        CHECK(ReviewUndo::check(move, &provider, &history, scope).isEmpty());
    }
    SECTION("a size change blocks the default check") {
        std::ofstream(sorted) << "longer";
        CHECK_FALSE(ReviewUndo::check(move, &provider, &history, scope).isEmpty());
    }
    SECTION("a timestamp change blocks the default check") {
        constexpr auto edit_interval = std::chrono::minutes(1);
        std::filesystem::last_write_time(sorted, std::filesystem::last_write_time(sorted) + edit_interval);
        CHECK_FALSE(ReviewUndo::check(move, &provider, &history, scope).isEmpty());
    }
    SECTION("previous combined fingerprints remain usable") {
        recorded.file_proof = full.substr(full.rfind(':') + 1);
        CHECK(ReviewUndo::check(recorded, &provider, &history, scope).isEmpty());
        history.set_verify_contents(true);
        REQUIRE(ReviewUndo::check(recorded, &provider, &history, scope).isEmpty());
        const auto timestamp = std::filesystem::last_write_time(sorted);
        std::ofstream(sorted) << "xyz";
        std::filesystem::last_write_time(sorted, timestamp);
        CHECK_FALSE(ReviewUndo::check(recorded, &provider, &history, scope).isEmpty());
    }
}

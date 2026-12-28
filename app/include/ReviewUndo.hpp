#pragma once

#include "ReviewHistoryStore.hpp"
#include <QString>

class IStorageProvider;

/** @brief Shared verification and per-operation restore for every review undo entry point. */
namespace ReviewUndo {

/** @brief Distinguishes explicit historical selection from the current or last run. */
enum class Scope { Recent, Historical };

/**
 * @brief Record local file identity, content and the resolved parent paths.
 * @param entry Successful move with provider and both paths populated.
 * @return Verification evidence, empty when unavailable.
 */
[[nodiscard]] std::string fingerprint(const ReviewHistoryStore::Entry& entry);

/**
 * @brief Preview an undo without reserving a row or moving an item.
 * @param entry Persisted or transient move.
 * @param provider Recorded provider, or null if offline.
 * @param store History for checking later dependencies.
 * @param scope Whether this is historical selection.
 * @return Empty if ready, otherwise a blocking reason.
 */
[[nodiscard]] QString check(const ReviewHistoryStore::Entry& entry, const IStorageProvider* provider,
                            const ReviewHistoryStore* store, Scope scope);

/**
 * @brief Reserve, recheck and reverse one move, recording completion individually.
 * @param entry Operation to reverse.
 * @param provider Recorded provider, or null if offline.
 * @param store Shared history when the move has a persistent row.
 * @param scope Whether this is historical selection.
 * @param detail Blocking reason or persistence warning.
 * @return True only when the provider restored the item.
 */
[[nodiscard]] bool restore(const ReviewHistoryStore::Entry& entry, const IStorageProvider* provider,
                           ReviewHistoryStore* store, Scope scope, QString& detail);

} // namespace ReviewUndo

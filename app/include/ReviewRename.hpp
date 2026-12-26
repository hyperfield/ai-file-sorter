#pragma once

#include "StorageProvider.hpp"

#include <string>

/**
 * @brief A reviewed in-place rename, with identical paths for preview, apply and undo.
 *
 * The caller selects a unique, validated leaf name before constructing the plan.
 * Planning does not query storage or reserve the destination.
 */
class ReviewRename {
public:
    /**
     * @brief Prepare both paths relative to the same source directory.
     * @param directory Provider directory containing the source.
     * @param original_name Current filename.
     * @param final_name Reviewed filename with its extension resolved.
     */
    ReviewRename(const std::string& directory,
                 const std::string& original_name,
                 const std::string& final_name);

    /**
     * @brief Recheck both paths at approval time and request one provider move.
     * @param provider Active storage provider responsible for the mutation.
     * @return Skip reason, provider failure, or the successful move metadata for history and undo.
     */
    [[nodiscard]] StorageMutationResult apply(const IStorageProvider& provider) const;

    const std::string source;       ///< Original provider path.
    const std::string destination;  ///< Proposed path in the original directory.
};

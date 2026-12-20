#pragma once
#include "HeadlessAnalysisCommand.hpp"
#include <optional>
#include <string>

/** @brief Validate headless output paths before writing any status or review data. */
namespace HeadlessOutputPaths {
/** @brief Reject output aliases of selected inputs, review plans and settings files.
 * @param options Parsed command paths. @return Diagnostic, or no value for safe paths.
 * @throws std::filesystem::filesystem_error If a path cannot be resolved safely.
 */
std::optional<std::string> validate(const HeadlessAnalysisCommand::Options& options);
}

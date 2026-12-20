#pragma once
#include "HeadlessAnalysisCommand.hpp"
#include <functional>

/** @brief Execute a headless operation with safe output paths and terminal error reporting. */
namespace HeadlessCommandBoundary {
/** @brief Validate outputs, execute synchronously, and publish unexpected failures.
 * @param options Parsed command options. @param execute Command implementation.
 * @param out JSON status stream. @param err Diagnostic stream. @return Process exit code.
 */
int run(const HeadlessAnalysisCommand::Options& options, const std::function<int()>& execute,
         std::ostream& out, std::ostream& err);
}

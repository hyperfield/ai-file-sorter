#include "HeadlessCommandBoundary.hpp"
#include "HeadlessOutputPaths.hpp"
#include "HeadlessStatusJson.hpp"
#include <exception>

using HeadlessStatusJson::emit_status;

int HeadlessCommandBoundary::run(const HeadlessAnalysisCommand::Options& options,
                                  const std::function<int()>& execute,
                                  std::ostream& out, std::ostream& err)
{
    bool outputs_validated = false;
    auto status_options = options;
    try {
        if (auto error = HeadlessOutputPaths::validate(options)) {
            status_options.status_file.reset();
            emit_status(status_options, "failed", "Invalid headless output path.", *error,
                        std::nullopt, out, err);
            return HeadlessAnalysisCommand::Usage;
        }
        outputs_validated = true;
        return execute();
    } catch (const std::exception& error) {
        err << error.what() << '\n';
        if (!outputs_validated) status_options.status_file.reset();
        try {
            emit_status(status_options, "failed", "Headless command failed.", error.what(),
                        std::nullopt, out, err);
        } catch (const std::exception& output_error) {
            err << output_error.what() << '\n';
        }
        return HeadlessAnalysisCommand::Failure;
    }
}

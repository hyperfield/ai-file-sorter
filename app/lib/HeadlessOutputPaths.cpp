#include "HeadlessOutputPaths.hpp"
#include "Utils.hpp"
#include <QString>
#include <filesystem>
#include <vector>

namespace {
bool aliases(const std::filesystem::path& left, const std::filesystem::path& right)
{
    std::error_code error;
    if (std::filesystem::equivalent(left, right, error) && !error) return true;
    const auto a = std::filesystem::weakly_canonical(std::filesystem::absolute(left));
    const auto b = std::filesystem::weakly_canonical(std::filesystem::absolute(right));
#ifdef _WIN32
    return QString::fromStdString(Utils::path_to_utf8(a)).compare(
        QString::fromStdString(Utils::path_to_utf8(b)), Qt::CaseInsensitive) == 0;
#else
    return a == b;
#endif
}

std::optional<std::string> validate_output(const std::filesystem::path& output,
                                          const std::vector<std::filesystem::path>& inputs)
{
    if (output.empty() || std::filesystem::is_directory(output))
        return "Headless output must name a file.";
    for (const auto& input : inputs) {
        if (aliases(output, input)) return "Headless output aliases an input or another output file.";
    }
    return std::nullopt;
}
}

std::optional<std::string> HeadlessOutputPaths::validate(const HeadlessAnalysisCommand::Options& options)
{
    auto inputs = options.paths;
    if (options.settings_overrides_file) inputs.push_back(*options.settings_overrides_file);
    if (options.status_file) {
        auto status_inputs = inputs;
        if (options.review_file) status_inputs.push_back(*options.review_file);
        if (auto error = validate_output(*options.status_file, status_inputs)) return error;
    }
    if (options.request_mode == HeadlessAnalysisCommand::RequestMode::Analyze && options.review_file)
        return validate_output(*options.review_file, inputs);
    return std::nullopt;
}

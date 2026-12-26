#include "ReviewRename.hpp"

#include "Utils.hpp"

ReviewRename::ReviewRename(const std::string& directory,
                           const std::string& original_name,
                           const std::string& final_name)
    : source(Utils::path_to_utf8(Utils::utf8_to_path(directory) / Utils::utf8_to_path(original_name))),
      destination(Utils::path_to_utf8(Utils::utf8_to_path(directory) / Utils::utf8_to_path(final_name)))
{
}

StorageMutationResult ReviewRename::apply(const IStorageProvider& provider) const
{
    if (!provider.path_exists(source)) {
        return {.skipped = true, .message = "Source path is missing.", .metadata = {}};
    }
    if (provider.path_exists(destination)) {
        return {.skipped = true, .message = "Destination path already exists.", .metadata = {}};
    }
    return provider.move_entry(source, destination);
}

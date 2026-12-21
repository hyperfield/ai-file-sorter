#pragma once

#include <filesystem>

/**
 * @brief Copy a synthetic PDF fixture to a temporary input path.
 * @param fixture Name of the fixture in tests/fixtures/pdf_ocr.
 * @param destination Native destination path used for the test analysis.
 */
inline void copy_pdf_ocr_fixture(const char* fixture, const std::filesystem::path& destination)
{
    const auto directory = std::filesystem::path(__FILE__).parent_path().parent_path() / "fixtures" / "pdf_ocr";
    std::filesystem::copy_file(directory / fixture, destination);
}

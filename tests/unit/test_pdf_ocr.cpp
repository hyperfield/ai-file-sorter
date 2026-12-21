#include "ContentAnalysisUnavailable.hpp"
#include "DocumentTextAnalyzer.hpp"
#include "ILLMClient.hpp"
#include "PdfOcrTestFixtures.hpp"
#include "PdfTextExtractor.hpp"
#include "TestHelpers.hpp"

#include <QFile>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <stdexcept>
#include <vector>

namespace {
class PdfPromptClient final : public ILLMClient {
public:
    std::string categorize_file(const std::string&, const std::string&, FileType,
                                const std::string&) override { return {}; }
    std::string complete_prompt(const std::string& prompt, int) override
    {
        prompts.push_back(prompt);
        return R"({"summary":"Orchard supply invoice for apple harvesting equipment.","filename":"orchard_supply_invoice"})";
    }
    void set_prompt_logging_enabled(bool) override {}
    std::vector<std::string> prompts;
};

QByteArray read_pdf(const std::filesystem::path& path)
{
    QFile file(QString::fromStdString(Utils::path_to_utf8(path)));
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}
} // namespace

TEST_CASE("Scanned PDFs supply OCR text to document summaries and rename suggestions", "[pdf-ocr]")
{
    QtAppContext qt;
    EnvVarGuard languages("AI_FILE_SORTER_OCR_LANGUAGES", "eng");
    TempDir temp;
    const auto path = temp.path() / Utils::utf8_to_path("scan_\xc3\xa9.PDF");
    copy_pdf_ocr_fixture("scanned_invoice.pdf", path);
    const auto original = read_pdf(path);
    PdfPromptClient client;
    const auto result = DocumentTextAnalyzer().analyze(path, client);
    REQUIRE(client.prompts.size() == 1);
    CHECK(client.prompts.front().find("ORCHARD SUPPLY INVOICE") != std::string::npos);
    CHECK(client.prompts.front().find("apple harvesting equipment") != std::string::npos);
    CHECK(result.summary.find("Orchard supply invoice") != std::string::npos);
    CHECK(result.suggested_name == "orchard_supply_invoice.PDF");
    CHECK(read_pdf(path) == original);
}

TEST_CASE("Mixed PDFs combine embedded text and scanned pages in order", "[pdf-ocr]")
{
    QtAppContext qt;
    EnvVarGuard languages("AI_FILE_SORTER_OCR_LANGUAGES", "eng");
    TempDir temp;
    const auto path = temp.path() / "mixed.pdf";
    copy_pdf_ocr_fixture("mixed_invoice.pdf", path);
    const auto text = PdfTextExtractor::extract(path, kDefaultDocumentAnalyzerMaxCharacters, {});
    const auto cover = text.find("DIGITAL COVER PAGE FOR INVOICE");
    const auto scanned = text.find("ORCHARD SUPPLY INVOICE");
    const auto appendix = text.find("DIGITAL APPENDIX FOR THE INVOICE");
    REQUIRE(cover != std::string::npos);
    REQUIRE(scanned != std::string::npos);
    REQUIRE(appendix != std::string::npos);
    CHECK(cover < scanned);
    CHECK(scanned < appendix);
    CHECK(text.find("apple harvesting equipment") != std::string::npos);
}

TEST_CASE("Searchable PDFs do not require an initialized OCR engine", "[pdf-ocr]")
{
    QtAppContext qt;
    TempDir temp;
    EnvVarGuard missing_data("TESSDATA_PREFIX", Utils::path_to_utf8(temp.path() / "missing-models"));
    EnvVarGuard languages("AI_FILE_SORTER_OCR_LANGUAGES", "unavailable_language");
    const auto path = temp.path() / "searchable.pdf";
    copy_pdf_ocr_fixture("searchable.pdf", path);
    CHECK(PdfTextExtractor::extract(path, 8000, {}) == "SEARCHABLE DOCUMENT WITH EMBEDDED TEXT");
}

TEST_CASE("Blank scanned PDFs retain the unavailable-content outcome", "[pdf-ocr]")
{
    QtAppContext qt;
    EnvVarGuard languages("AI_FILE_SORTER_OCR_LANGUAGES", "eng");
    TempDir temp;
    const auto path = temp.path() / "blank.pdf";
    copy_pdf_ocr_fixture("blank_scan.pdf", path);
    PdfPromptClient client;
    CHECK_THROWS_AS(DocumentTextAnalyzer().analyze(path, client), ContentAnalysisUnavailable);
    CHECK(client.prompts.empty());
}

TEST_CASE("PDF OCR respects document extraction limits and cancellation", "[pdf-ocr]")
{
    QtAppContext qt;
    EnvVarGuard languages("AI_FILE_SORTER_OCR_LANGUAGES", "eng");
    TempDir temp;
    const auto path = temp.path() / "source.pdf";
    copy_pdf_ocr_fixture("scanned_invoice.pdf", path);
    constexpr std::size_t max_bytes = 30;
    const auto text = PdfTextExtractor::extract(path, max_bytes, {});
    CHECK(text.size() <= max_bytes);
    CHECK(text.starts_with("ORCHARD SUPPLY INVOICE"));

    DocumentTextAnalyzer::Settings settings;
    int checks = 0;
    settings.should_stop = [&] { return ++checks >= 3; };
    PdfPromptClient client;
    CHECK_THROWS_WITH(DocumentTextAnalyzer(settings).analyze(path, client), "Document analysis cancelled.");
    CHECK(client.prompts.empty());
}

TEST_CASE("Missing PDF OCR language data is retryable", "[pdf-ocr]")
{
    QtAppContext qt;
    TempDir temp;
    EnvVarGuard missing_data("TESSDATA_PREFIX", Utils::path_to_utf8(temp.path() / "missing-models"));
    EnvVarGuard languages("AI_FILE_SORTER_OCR_LANGUAGES", "unavailable_language");
    const auto path = temp.path() / "scan.pdf";
    copy_pdf_ocr_fixture("scanned_invoice.pdf", path);
    PdfPromptClient client;
    try {
        DocumentTextAnalyzer().analyze(path, client);
        FAIL("OCR unexpectedly succeeded without the requested model");
    } catch (const ContentAnalysisUnavailable&) {
        FAIL("Missing OCR language data must not be cached as unreadable content");
    } catch (const std::runtime_error& error) {
        CHECK(std::string(error.what()).find("OCR") != std::string::npos);
    }
    CHECK(client.prompts.empty());
}

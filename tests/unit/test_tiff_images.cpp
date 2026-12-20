#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "ContentAnalysisCache.hpp"
#include "FileCategoryPolicy.hpp"
#include "ImageDecodeUtils.hpp"
#include "ImageRenameMetadataService.hpp"
#include "LlavaImageAnalyzer.hpp"
#include "TestHelpers.hpp"
#include "TiffImageDecoder.hpp"
#include "TiffCmykDecoder.hpp"
#include "TiffTestFixtures.hpp"

#include <QColorSpace>
#include <QFile>
#include <QImageReader>
#include <algorithm>
#include <cmath>

namespace {
QString name(const std::filesystem::path& path) { return QString::fromStdString(Utils::path_to_utf8(path)); }
} // namespace

TEST_CASE("TIFF recognition and shared previews do not depend on a Qt TIFF plugin", "[tiff]")
{
    QtAppContext qt;
    TempDir folder;
    const auto extension = GENERATE(".tif", ".TIFF");
    const auto path = folder.path() / Utils::utf8_to_path(std::string("été_東京") + extension);
    TiffTestFixtures::write(path);
    const auto hash = ContentAnalysisCache::make_key(path, "test");
    REQUIRE(hash);
    CHECK(LlavaImageAnalyzer::is_supported_image(path));
    CHECK(LlavaImageAnalyzerTestAccess::can_transcode_webp_for_visual_analysis(path));
    CHECK(FileCategoryPolicy::is_supported_image_file_name(Utils::path_to_utf8(path.filename())));
    CHECK(TiffImageDecoder::accepts(name(path)));
    CHECK(LlavaImageAnalyzerTestAccess::sanitize_filename("lake view TIFF", 3) == "lake_view");
    std::string error;
    const auto image = ImageDecodeUtils::decode_image(name(path), {}, &error);
    REQUIRE_FALSE(image.isNull());
    CHECK(error.empty());
    CHECK(image.size() == QSize(2, 3));
    CHECK(image.pixelColor(0, 0) == QColor(Qt::red));
    CHECK(image.textKeys().isEmpty());
    CHECK(image.colorSpace() == QColorSpace(QColorSpace::SRgb));
    CHECK(ContentAnalysisCache::make_key(path, "test")->sha256 == hash->sha256);
}

TEST_CASE("TIFF previews apply all eight orientations exactly once", "[tiff]")
{
    TempDir folder;
    const auto orientation = GENERATE(1, 2, 3, 4, 5, 6, 7, 8);
    TiffTestFixtures::Page page;
    page.orientation = static_cast<std::uint16_t>(orientation);
    const auto path = folder.path() / "oriented.tiff";
    TiffTestFixtures::write(path, {page});
    const std::array<std::array<Qt::GlobalColor, 6>, 8> expected{{
        {Qt::red, Qt::green, Qt::blue, Qt::white, Qt::yellow, Qt::cyan},
        {Qt::green, Qt::red, Qt::white, Qt::blue, Qt::cyan, Qt::yellow},
        {Qt::cyan, Qt::yellow, Qt::white, Qt::blue, Qt::green, Qt::red},
        {Qt::yellow, Qt::cyan, Qt::blue, Qt::white, Qt::red, Qt::green},
        {Qt::red, Qt::blue, Qt::yellow, Qt::green, Qt::white, Qt::cyan},
        {Qt::yellow, Qt::blue, Qt::red, Qt::cyan, Qt::white, Qt::green},
        {Qt::cyan, Qt::white, Qt::green, Qt::yellow, Qt::blue, Qt::red},
        {Qt::green, Qt::white, Qt::cyan, Qt::red, Qt::blue, Qt::yellow}
    }};
    std::string error;
    const auto image = TiffImageDecoder::decode(name(path), {}, &error);
    INFO(error);
    REQUIRE_FALSE(image.isNull());
    CHECK(image.size() == (orientation <= 4 ? QSize(2, 3) : QSize(3, 2)));
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            CHECK(image.pixelColor(x, y) == QColor(expected[orientation - 1][y * image.width() + x]));
}

TEST_CASE("TIFF compressed strips tiles separate planes and BigTIFF produce display pixels", "[tiff]")
{
    TempDir folder;
    TiffTestFixtures::Page page;
    bool big = false;
    SECTION("LZW strips") { page.compression = COMPRESSION_LZW; }
    SECTION("Deflate strips") { page.compression = COMPRESSION_ADOBE_DEFLATE; }
    SECTION("separate RGB planes") { page.planar = PLANARCONFIG_SEPARATE; }
    SECTION("compressed tile") { page.tiled = true; page.compression = COMPRESSION_LZW; }
    SECTION("BigTIFF") { big = true; }
    const auto path = folder.path() / "layout.tiff";
    TiffTestFixtures::write(path, {page}, big);
    std::string error;
    const auto image = TiffImageDecoder::decode(name(path), {}, &error);
    INFO(error);
    REQUIRE_FALSE(image.isNull());
    CHECK(image.size() == QSize(2, 3));
    CHECK(image.pixelColor(0, 0) == QColor(Qt::red));
    CHECK(image.pixelColor(1, 2) == QColor(Qt::cyan));
}

TEST_CASE("TIFF display decoding scales integer samples and converts standard photometrics", "[tiff]")
{
    TempDir folder;
    TiffTestFixtures::Page page;
    page.colors = {Qt::white, QColor(128, 128, 128), Qt::black};
    QColor expected = Qt::white;
    SECTION("16-bit RGB") { page.bits = 16; }
    SECTION("16-bit grayscale") { page.bits = 16; page.samples = 1; page.photometric = PHOTOMETRIC_MINISBLACK; }
    SECTION("8-bit grayscale") { page.samples = 1; page.photometric = PHOTOMETRIC_MINISBLACK; }
    SECTION("one-bit bilevel") { page.bits = 1; page.samples = 1; page.photometric = PHOTOMETRIC_MINISBLACK; }
    SECTION("CMYK") { page.photometric = PHOTOMETRIC_SEPARATED; page.samples = 4; page.colors = {Qt::red}; expected = Qt::red; }
    SECTION("unassociated alpha") { page.samples = 4; page.colors = {QColor(240, 120, 60, 128)}; expected = page.colors[0]; }
    SECTION("16-bit alpha") { page.bits = 16; page.samples = 4; page.colors = {QColor(240, 120, 60, 128)}; expected = page.colors[0]; }
    SECTION("palette") { page.photometric = PHOTOMETRIC_PALETTE; page.samples = 1; page.colors = {Qt::black}; expected = Qt::red; }
    const auto path = folder.path() / "samples.tiff";
    TiffTestFixtures::write(path, {page});
    std::string error;
    const auto image = TiffImageDecoder::decode(name(path), {}, &error);
    INFO(error);
    REQUIRE_FALSE(image.isNull());
    const auto actual = image.pixelColor(0, 0);
    CHECK(std::abs(actual.red() - expected.red()) <= 1);
    CHECK(std::abs(actual.green() - expected.green()) <= 1);
    CHECK(std::abs(actual.blue() - expected.blue()) <= 1);
    CHECK(actual.alpha() == expected.alpha());
    if (page.bits == 16 && page.samples != 4) CHECK(std::abs(image.pixelColor(1, 0).red() - 128) <= 1);
}

TEST_CASE("TIFF RGB color profiles are converted to sRGB only in the preview", "[tiff]")
{
    TempDir folder;
    TiffTestFixtures::Page page;
    page.colors = {QColor(100, 120, 140)};
    const QColorSpace source(QColorSpace::AdobeRgb);
    page.profile = source.iccProfile();
    REQUIRE_FALSE(page.profile.isEmpty());
    const auto path = folder.path() / "profiled.tiff";
    TiffTestFixtures::write(path, {page});
    const auto hash = ContentAnalysisCache::make_key(path, "test")->sha256;
    const auto image = TiffImageDecoder::decode(name(path));
    REQUIRE_FALSE(image.isNull());
    QImage reference(1, 1, QImage::Format_ARGB32_Premultiplied);
    reference.fill(page.colors[0]);
    reference.setColorSpace(source);
    reference.convertToColorSpace(QColorSpace::SRgb);
    CHECK(image.pixelColor(0, 0) == reference.pixelColor(0, 0));
    CHECK(image.colorSpace() == QColorSpace(QColorSpace::SRgb));
    CHECK(ContentAnalysisCache::make_key(path, "test")->sha256 == hash);
}

TEST_CASE("Small uncompressed TIFF tiles display unsigned and legacy undefined samples", "[tiff]")
{
    TempDir folder;
    TiffTestFixtures::Page page;
    page.width = 19;
    page.height = 21;
    page.tiled = true;
    page.sample_format = GENERATE(SAMPLEFORMAT_UINT, SAMPLEFORMAT_VOID);
    const bool grayscale = GENERATE(false, true);
    if (grayscale) {
        page.photometric = PHOTOMETRIC_MINISBLACK;
        page.samples = 1;
        page.colors = {Qt::black, QColor(128, 128, 128), Qt::white};
    }
    const auto path = folder.path() / "legacy-tiles.tif";
    TiffTestFixtures::write(path, {page});
    const auto hash = ContentAnalysisCache::make_key(path, "test")->sha256;
    std::string error;
    const auto image = TiffImageDecoder::decode(name(path), {}, &error);
    INFO(error);
    REQUIRE_FALSE(image.isNull());
    for (std::uint32_t y = 0; y < page.height; ++y)
        for (std::uint32_t x = 0; x < page.width; ++x)
            CHECK(image.pixelColor(x, y) == TiffTestFixtures::pixel(page, x, y));
    CHECK(ContentAnalysisCache::make_key(path, "test")->sha256 == hash);
}

TEST_CASE("CMYK16 TIFF strips tiles planes and byte orders preserve source pixels", "[tiff][cmyk16]")
{
    TempDir folder;
    TiffTestFixtures::Page page;
    page.width = 19;
    page.height = 21;
    page.bits = 16;
    page.samples = 4;
    page.photometric = PHOTOMETRIC_SEPARATED;
    page.black = 128;
    page.wide_offset = 123; // Avoid replicated bytes hiding broken endianness handling.
    page.rows_per_strip = 3;
    page.planar = GENERATE(PLANARCONFIG_CONTIG, PLANARCONFIG_SEPARATE);
    page.tiled = GENERATE(false, true);
    page.compression = GENERATE(COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_ADOBE_DEFLATE);
    const bool big = GENERATE(false, true);
    const bool big_endian = GENERATE(false, true);
    const auto path = folder.path() / Utils::utf8_to_path("CMYK_été_東京.tiff");
    TiffTestFixtures::write(path, {page}, big, big_endian);
    const auto hash = ContentAnalysisCache::make_key(path, "test")->sha256;
    std::string error;
    const auto image = TiffImageDecoder::decode(name(path), {}, &error);
    INFO(error);
    REQUIRE_FALSE(image.isNull());
    CHECK(image.size() == QSize(page.width, page.height));
    for (std::uint32_t y = 0; y < page.height; ++y) {
        for (std::uint32_t x = 0; x < page.width; ++x) {
            const auto source = TiffTestFixtures::pixel(page, x, y);
            const auto actual = image.pixelColor(x, y);
            CHECK(std::abs(actual.red() - source.red() * (255 - page.black) / 255) <= 1);
            CHECK(std::abs(actual.green() - source.green() * (255 - page.black) / 255) <= 1);
            CHECK(std::abs(actual.blue() - source.blue() * (255 - page.black) / 255) <= 1);
            CHECK(actual.alpha() == 255);
        }
    }
    CHECK(ContentAnalysisCache::make_key(path, "test")->sha256 == hash);
}

TEST_CASE("JPEG-compressed TIFF pixels are decoded without converting the source file", "[tiff]")
{
    TempDir folder;
    REQUIRE(TIFFIsCODECConfigured(COMPRESSION_JPEG));
    TiffTestFixtures::Page page;
    page.width = page.height = 16;
    page.colors = {Qt::red};
    page.compression = COMPRESSION_JPEG;
    const auto path = folder.path() / "jpeg.tiff";
    TiffTestFixtures::write(path, {page});
    const auto hash = ContentAnalysisCache::make_key(path, "test")->sha256;
    const auto image = TiffImageDecoder::decode(name(path));
    REQUIRE_FALSE(image.isNull());
    CHECK(image.size() == QSize(16, 16));
    CHECK(image.pixelColor(0, 0).red() >= 250);
    CHECK(image.pixelColor(0, 0).green() <= 2);
    CHECK(image.pixelColor(0, 0).blue() <= 2);
    CHECK(ContentAnalysisCache::make_key(path, "test")->sha256 == hash);
}

TEST_CASE("CMYK16 previews reject truncated blocks and bound aggregate plane memory", "[tiff][cmyk16]")
{
    TempDir folder;
    const auto path = folder.path() / "bounded-cmyk.tiff";
    TiffTestFixtures::Page page;
    page.bits = 16;
    page.samples = 4;
    page.photometric = PHOTOMETRIC_SEPARATED;
    SECTION("truncated raw strip") {
        TiffTestFixtures::write(path, {page});
        const auto length = static_cast<std::uint32_t>(std::filesystem::file_size(path));
        TiffTestFixtures::replace_long(path, TIFFTAG_STRIPOFFSETS, length - 1);
        const auto hash = ContentAnalysisCache::make_key(path, "test")->sha256;
        std::string error;
        CHECK(TiffImageDecoder::decode(name(path), {}, &error).isNull());
        CHECK_FALSE(error.empty());
        CHECK(ContentAnalysisCache::make_key(path, "test")->sha256 == hash);
    }
    SECTION("all four plane buffers count toward the cap") {
        page.planar = PLANARCONFIG_SEPARATE;
        TiffTestFixtures::write(path, {page});
#ifdef _WIN32
        TIFF* raw = TIFFOpenW(path.c_str(), "r");
#else
        TIFF* raw = TIFFOpen(Utils::path_to_utf8(path).c_str(), "r");
#endif
        std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(raw, TIFFClose);
        REQUIRE(tiff);
        const auto plane_bytes = TIFFStripSize64(tiff.get());
        const auto budget_for_two_planes = plane_bytes * 2;
        CHECK_THROWS(TiffCmykDecoder::decode(tiff.get(), QSize(page.width, page.height), budget_for_two_planes));
    }
}

TEST_CASE("TIFF analysis uses the first full-size page and preserves all source pages", "[tiff]")
{
    TempDir folder;
    TiffTestFixtures::Page thumbnail, primary, later;
    thumbnail.reduced = true;
    thumbnail.colors = {Qt::black};
    primary.colors = {Qt::red};
    later.colors = {Qt::green};
    const auto path = folder.path() / "multipage.tiff";
    TiffTestFixtures::write(path, {thumbnail, primary, later});
    const auto hash = ContentAnalysisCache::make_key(path, "test")->sha256;
    const auto image = TiffImageDecoder::decode(name(path));
    REQUIRE_FALSE(image.isNull());
    CHECK(image.pixelColor(0, 0) == QColor(Qt::red));
    CHECK(ContentAnalysisCache::make_key(path, "test")->sha256 == hash);
}

TEST_CASE("Damaged and unsupported TIFFs fail without changing source bytes", "[tiff]")
{
    TempDir folder;
    const auto path = folder.path() / "invalid.tiff";
    SECTION("truncated TIFF header") { QFile file(name(path)); REQUIRE(file.open(QIODevice::WriteOnly)); file.write("II*\0", 4); }
    SECTION("floating-point samples") { TiffTestFixtures::Page page; page.bits = 32; TiffTestFixtures::write(path, {page}); }
    SECTION("signed integer samples") { TiffTestFixtures::Page page; page.bits = 16; page.sample_format = SAMPLEFORMAT_INT; TiffTestFixtures::write(path, {page}); }
    SECTION("only reduced pages") { TiffTestFixtures::Page page; page.reduced = true; TiffTestFixtures::write(path, {page}); }
    const auto hash = ContentAnalysisCache::make_key(path, "test")->sha256;
    std::string error;
    CHECK(TiffImageDecoder::decode(name(path), {}, &error).isNull());
    CHECK_FALSE(error.empty());
    CHECK(ContentAnalysisCache::make_key(path, "test")->sha256 == hash);
}

TEST_CASE("Classic TIFF and BigTIFF metadata use primary-page dates EXIF precedence and local GPS", "[tiff]")
{
    TempDir folder, config;
    const bool big = GENERATE(false, true);
    const auto path = folder.path() / Utils::utf8_to_path("dates_東京.tiff");
    TiffTestFixtures::write(path, {TiffTestFixtures::Page{}}, big);
    TiffTestFixtures::annotate(path);
    const auto hash = ContentAnalysisCache::make_key(path, "test")->sha256;
    const auto metadata = TiffImageDecoder::read_metadata(name(path));
    REQUIRE(metadata);
    REQUIRE_FALSE(metadata->capture_dates.empty());
    CHECK(metadata->capture_dates.front() == "2018:07:08 09:10:11");
    CHECK(metadata->latitude == -10.5);
    CHECK(metadata->longitude == 20.25);
    ImageRenameMetadataService reader(Utils::path_to_utf8(config.path()));
    CHECK(reader.extract_capture_date(path) == "2018-07-08");
    CHECK(ContentAnalysisCache::make_key(path, "test")->sha256 == hash);
}

TEST_CASE("TIFF previews reject oversized rasters profiles and truncated strips", "[tiff]")
{
    TempDir folder;
    const auto path = folder.path() / "bounded.tiff";
    TiffTestFixtures::Page page;
    bool expect_size_limit = false;
    SECTION("untrusted dimensions are checked before allocating the raster") {
        TiffTestFixtures::write(path);
        TiffTestFixtures::replace_long(path, TIFFTAG_IMAGEWIDTH, 1'000'000);
        TiffTestFixtures::replace_long(path, TIFFTAG_IMAGELENGTH, 1'000'000);
        TiffTestFixtures::replace_long(path, TIFFTAG_ROWSPERSTRIP, 1'000'000);
        expect_size_limit = true;
    }
    SECTION("oversized ICC profiles") {
        page.profile = QByteArray(4 * 1024 * 1024 + 1, 'x');
        TiffTestFixtures::write(path, {page});
    }
    SECTION("truncated pixel strip") {
        TiffTestFixtures::write(path);
        const auto length = static_cast<std::uint32_t>(std::filesystem::file_size(path));
        TiffTestFixtures::replace_long(path, TIFFTAG_STRIPOFFSETS, length - 1);
    }
    const auto hash = ContentAnalysisCache::make_key(path, "test")->sha256;
    std::string error;
    CHECK(TiffImageDecoder::decode(name(path), {}, &error).isNull());
    CHECK_FALSE(error.empty());
    if (expect_size_limit) CHECK(error.find("256 MiB") != std::string::npos);
    CHECK(ContentAnalysisCache::make_key(path, "test")->sha256 == hash);
}

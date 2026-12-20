#include "TiffImageDecoder.hpp"
#include "TiffCmykDecoder.hpp"
#include "Logger.hpp"

#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QTransform>
#include <tiffio.h>
#include <tiffvers.h>
#include <array>
#include <algorithm>
#include <bit>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>
#include <spdlog/spdlog.h>

namespace {
constexpr std::uint64_t kMiB = 1024 * 1024;
constexpr qint64 kMaximumInputBytes = 1024 * kMiB;
constexpr std::uint64_t kMaximumRasterBytes = 256 * kMiB;
constexpr std::uint64_t kMaximumCodecBytes = 512 * kMiB;
constexpr std::uint32_t kMaximumProfileBytes = 4 * kMiB;
constexpr std::uint32_t kMaximumBlocks = 1'000'000;
constexpr std::size_t kMaximumDirectories = 64;
constexpr std::size_t kDiagnosticBytes = 1024; // TIFFRGBAImageOK's documented buffer size.
constexpr std::uint16_t kMaximumIntegerBits = 16;
constexpr std::size_t kMaximumDateBytes = 32;
constexpr double kMinutesPerDegree = 60.0;
constexpr double kSecondsPerDegree = 3600.0;
constexpr double kLatitudeLimit = 90.0;
constexpr double kLongitudeLimit = 180.0;
constexpr std::uint64_t kDisplayBytesPerPixel = sizeof(std::uint32_t);
constexpr toff_t kSeekFailure = static_cast<toff_t>(-1);
using Tiff = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

struct Input {
    QFile file;
    std::array<char, kDiagnosticBytes> diagnostic{};
    std::vector<std::byte> raw_tile_buffer;
    explicit Input(const QString& path) : file(path) {}
};

tmsize_t read_bytes(thandle_t handle, void* buffer, tmsize_t count)
{
    if (count < 0 || static_cast<std::uint64_t>(count) > kMaximumCodecBytes) return -1;
    return static_cast<tmsize_t>(static_cast<Input*>(handle)->file.read(static_cast<char*>(buffer), count));
}
tmsize_t reject_write(thandle_t, void*, tmsize_t) { return -1; }
int keep_file_open(thandle_t) { return 0; }
toff_t input_size(thandle_t handle) { return static_cast<toff_t>(static_cast<Input*>(handle)->file.size()); }
int reject_mapping(thandle_t, void**, toff_t*) { return 0; }
void unmap_unused(thandle_t, void*, toff_t) {}

toff_t seek_bytes(thandle_t handle, toff_t offset, int origin)
{
    static_assert(sizeof(toff_t) == sizeof(std::int64_t));
    auto& file = static_cast<Input*>(handle)->file;
    qint64 base = 0;
    if (origin == SEEK_CUR) base = file.pos();
    else if (origin == SEEK_END) base = file.size();
    else if (origin != SEEK_SET) return kSeekFailure;
    const auto delta = std::bit_cast<std::int64_t>(offset);
    if (base < 0 || base > file.size()) return kSeekFailure;
    if (delta > file.size() - base || delta < -base) return kSeekFailure;
    const auto target = base + delta;
    return file.seek(target) ? static_cast<toff_t>(target) : kSeekFailure;
}

#if TIFFLIB_VERSION >= 20221213 // Reentrant options were introduced in libtiff 4.5.0.
int diagnostic(TIFF*, void* data, const char*, const char* format, va_list arguments)
{
    auto& input = *static_cast<Input*>(data);
    std::vsnprintf(input.diagnostic.data(), input.diagnostic.size(), format, arguments);
    return 1;
}
#endif

Tiff open_tiff(Input& input)
{
    if (!input.file.open(QIODevice::ReadOnly)) throw std::runtime_error(input.file.errorString().toStdString());
    if (input.file.size() <= 0 || input.file.size() > kMaximumInputBytes)
        throw std::runtime_error("TIFF input is empty or exceeds the 1 GiB input limit.");
    // QFile supplies Unicode access. Never change process-wide libtiff handlers
    // or enable memory mapping of an unbounded source file.
#if TIFFLIB_VERSION >= 20221213
    std::unique_ptr<TIFFOpenOptions, decltype(&TIFFOpenOptionsFree)> options(TIFFOpenOptionsAlloc(), TIFFOpenOptionsFree);
    if (!options) throw std::runtime_error("Cannot allocate TIFF decoder options.");
    TIFFOpenOptionsSetMaxSingleMemAlloc(options.get(), static_cast<tmsize_t>(kMaximumCodecBytes));
    TIFFOpenOptionsSetErrorHandlerExtR(options.get(), diagnostic, &input);
    TIFFOpenOptionsSetWarningHandlerExtR(options.get(), diagnostic, &input);
    auto* handle = TIFFClientOpenExt("AI File Sorter TIFF", "rm", &input, read_bytes, reject_write, seek_bytes,
        keep_file_open, input_size, reject_mapping, unmap_unused, options.get());
#else
    auto* handle = TIFFClientOpen("AI File Sorter TIFF", "rm", &input, read_bytes, reject_write, seek_bytes,
        keep_file_open, input_size, reject_mapping, unmap_unused);
#endif
    if (!handle) throw std::runtime_error("Cannot open TIFF image. " + std::string(input.diagnostic.data()));
    return Tiff(handle, TIFFClose);
}

void select_primary_page(TIFF* tiff)
{
    for (std::size_t index = 0; index < kMaximumDirectories; ++index) {
        std::uint32_t subfile_type = 0;
        TIFFGetFieldDefaulted(tiff, TIFFTAG_SUBFILETYPE, &subfile_type);
        if ((subfile_type & (FILETYPE_REDUCEDIMAGE | FILETYPE_MASK)) == 0) return;
        if (!TIFFReadDirectory(tiff)) throw std::runtime_error("TIFF has no readable full-size image page.");
    }
    throw std::runtime_error("TIFF exceeds the 64-directory search limit for a full-size image page.");
}

QSize image_size(TIFF* tiff)
{
    std::uint32_t width = 0, height = 0;
    if (!TIFFGetField(tiff, TIFFTAG_IMAGEWIDTH, &width) || !TIFFGetField(tiff, TIFFTAG_IMAGELENGTH, &height) || !width || !height)
        throw std::runtime_error("TIFF has missing or invalid image dimensions.");
    const auto pixels = static_cast<std::uint64_t>(width) * height;
    if (pixels > kMaximumRasterBytes / kDisplayBytesPerPixel || width > std::numeric_limits<int>::max() || height > std::numeric_limits<int>::max())
        throw std::runtime_error("TIFF exceeds the 256 MiB decoded preview limit.");
    return {static_cast<int>(width), static_cast<int>(height)};
}

void validate_samples(TIFF* tiff)
{
    std::uint16_t bits = 0, format = 0;
    TIFFGetFieldDefaulted(tiff, TIFFTAG_BITSPERSAMPLE, &bits);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLEFORMAT, &format);
    // Older tiled TIFF writers used DataType=0 (undefined). libtiff exposes
    // those byte/word samples as SAMPLEFORMAT_VOID; display them as unsigned.
    if ((format != SAMPLEFORMAT_UINT && format != SAMPLEFORMAT_VOID) || bits > kMaximumIntegerBits)
        throw std::runtime_error("TIFF preview supports unsigned integer samples up to 16 bits; signed and floating-point TIFFs are unsupported.");
    const auto block_bytes = TIFFIsTiled(tiff) ? TIFFTileSize64(tiff) : TIFFStripSize64(tiff);
    const auto blocks = TIFFIsTiled(tiff) ? TIFFNumberOfTiles(tiff) : TIFFNumberOfStrips(tiff);
    if (!block_bytes || block_bytes > kMaximumCodecBytes || blocks > kMaximumBlocks)
        throw std::runtime_error("TIFF strip/tile layout exceeds the decoder memory limits.");
    std::array<char, kDiagnosticBytes> error{};
    if (!TiffCmykDecoder::accepts(tiff) && !TIFFRGBAImageOK(tiff, error.data()))
        throw std::runtime_error("Unsupported TIFF pixels: " + std::string(error.data()));
}

QImage apply_orientation(QImage image, std::uint16_t orientation)
{
    struct Matrix { int xx, xy, yx, yy; };
    static constexpr std::array<Matrix, 8> transforms{{
        {1, 0, 0, 1}, {-1, 0, 0, 1}, {-1, 0, 0, -1}, {1, 0, 0, -1},
        {0, 1, 1, 0}, {0, 1, -1, 0}, {0, -1, -1, 0}, {0, -1, 1, 0}
    }};
    if (orientation < ORIENTATION_TOPLEFT || orientation > ORIENTATION_LEFTBOT)
        throw std::runtime_error("TIFF has an unsupported orientation tag.");
    if (orientation == ORIENTATION_TOPLEFT) return image;
    const auto& transform = transforms[orientation - 1];
    return image.transformed(QTransform(transform.xx, transform.xy, transform.yx, transform.yy, 0, 0));
}

QImage apply_color_profile(TIFF* tiff, QImage image)
{
    std::uint16_t photometric = 0;
    TIFFGetFieldDefaulted(tiff, TIFFTAG_PHOTOMETRIC, &photometric);
    std::uint32_t length = 0;
    void* bytes = nullptr;
    const bool rgb = photometric == PHOTOMETRIC_RGB || photometric == PHOTOMETRIC_PALETTE;
    if (TIFFGetField(tiff, TIFFTAG_ICCPROFILE, &length, &bytes)) {
        if (length > kMaximumProfileBytes) throw std::runtime_error("TIFF ICC profile exceeds the 4 MiB profile limit.");
        const auto space = QColorSpace::fromIccProfile(QByteArray(static_cast<const char*>(bytes), static_cast<int>(length)));
        if (rgb && space.isValid()) {
            image.setColorSpace(space);
            image.convertToColorSpace(QColorSpace::SRgb);
            return image;
        }
        if (auto logger = Logger::get_logger("core_logger"))
            logger->warn("TIFF ICC profile is unsupported for this preview; using unmanaged display RGB conversion.");
    }
    // libtiff supplies display RGB for grayscale/palette/CMYK. No source profile
    // or source pixel data is rewritten when an unprofiled display fallback is used.
    image.setColorSpace(QColorSpace::SRgb);
    return image;
}

void prepare_uncompressed_tiles(TIFF* tiff, std::vector<std::byte>& buffer)
{
    std::uint16_t compression = 0;
    TIFFGetFieldDefaulted(tiff, TIFFTAG_COMPRESSION, &compression);
    if (!TIFFIsTiled(tiff) || compression != COMPRESSION_NONE) return;
    const auto bytes = TIFFTileSize64(tiff);
    if (!bytes || bytes > kMaximumCodecBytes)
        throw std::runtime_error("TIFF raw tile buffer exceeds the decoder memory limits.");
    // libtiff 4.7.1 rounds its owned raw buffer up, then requires an exact
    // tile-size match in the RGBA reader. Supply a bounded, exact-size buffer
    // for small uncompressed tiles. Input keeps it alive until TIFFClose.
    buffer.resize(static_cast<std::size_t>(bytes));
    if (!TIFFReadBufferSetup(tiff, buffer.data(), static_cast<tmsize_t>(bytes)))
        throw std::runtime_error("Cannot prepare TIFF raw tile buffer.");
}

QImage decode_page(TIFF* tiff, std::vector<std::byte>& raw_tile_buffer)
{
    const auto size = image_size(tiff);
    validate_samples(tiff);
    std::uint16_t orientation = ORIENTATION_TOPLEFT;
    TIFFGetFieldDefaulted(tiff, TIFFTAG_ORIENTATION, &orientation);
    // Disable libtiff's partial orientation handling and apply the full TIFF
    // transform ourselves, including transposed orientations 5 through 8.
    TIFFSetField(tiff, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    if (TiffCmykDecoder::accepts(tiff)) {
        auto image = TiffCmykDecoder::decode(tiff, size, kMaximumCodecBytes);
        return apply_orientation(apply_color_profile(tiff, std::move(image)), orientation);
    }
    prepare_uncompressed_tiles(tiff, raw_tile_buffer);
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) throw std::runtime_error("Cannot allocate TIFF display preview.");
    auto* raster = reinterpret_cast<std::uint32_t*>(image.bits());
    if (!TIFFReadRGBAImageOriented(tiff, size.width(), size.height(), raster, ORIENTATION_TOPLEFT, 1))
        throw std::runtime_error("TIFF pixel data is damaged or its compression is unavailable.");
    const auto pixels = static_cast<std::size_t>(size.width()) * size.height();
    for (std::size_t index = 0; index < pixels; ++index) {
        const auto value = raster[index];
        raster[index] = qRgba(TIFFGetR(value), TIFFGetG(value), TIFFGetB(value), TIFFGetA(value));
    }
    return apply_orientation(apply_color_profile(tiff, std::move(image)), orientation);
}

std::optional<std::string> date_tag(TIFF* tiff, std::uint32_t tag)
{
    char* value = nullptr;
    if (!TIFFGetField(tiff, tag, &value) || !value) return {};
    std::size_t length = 0;
    while (length < kMaximumDateBytes && value[length] != '\0') ++length;
    if (!length || length == kMaximumDateBytes) return {};
    return std::string(value, length);
}

void read_dates(TIFF* tiff, TiffImageDecoder::Metadata& metadata)
{
    const auto fallback = date_tag(tiff, TIFFTAG_DATETIME);
    std::uint64_t exif = 0;
    if (TIFFGetField(tiff, TIFFTAG_EXIFIFD, &exif) && TIFFReadEXIFDirectory(tiff, exif)) {
        for (const auto tag : {EXIFTAG_DATETIMEORIGINAL, EXIFTAG_DATETIMEDIGITIZED})
            if (const auto value = date_tag(tiff, tag)) metadata.capture_dates.push_back(*value);
    }
    if (fallback) metadata.capture_dates.push_back(*fallback);
}

std::optional<double> gps_coordinate(TIFF* tiff, std::uint32_t tag, std::uint32_t reference,
                                     char positive, char negative, double maximum)
{
    double* dms = nullptr;
    char* direction = nullptr;
    if (!TIFFGetField(tiff, tag, &dms) || !TIFFGetField(tiff, reference, &direction) || !dms || !direction) return {};
    const bool finite = std::all_of(dms, dms + 3, [](double value) { return std::isfinite(value) && value >= 0; });
    if (!finite || dms[1] >= kMinutesPerDegree || dms[2] >= kMinutesPerDegree) return {};
    const auto value = dms[0] + dms[1] / kMinutesPerDegree + dms[2] / kSecondsPerDegree;
    if (value > maximum) return {};
    if (*direction == positive) return value;
    if (*direction == negative) return -value;
    return {};
}
} // namespace

bool TiffImageDecoder::accepts(const QString& path)
{
    const auto suffix = QFileInfo(path).suffix();
    return suffix.compare("tif", Qt::CaseInsensitive) == 0 || suffix.compare("tiff", Qt::CaseInsensitive) == 0;
}

QImage TiffImageDecoder::decode(const QString& path, const QSize& maximum_size, std::string* error)
{
    if (error) error->clear();
    try {
        Input input(path);
        auto tiff = open_tiff(input);
        select_primary_page(tiff.get());
        if (auto logger = Logger::get_logger("core_logger"); logger && !TIFFLastDirectory(tiff.get()))
            logger->info("TIFF preview uses the first full-size page; additional pages are preserved in '{}'", path.toStdString());
        auto image = decode_page(tiff.get(), input.raw_tile_buffer);
        if (maximum_size.isValid() && (image.width() > maximum_size.width() || image.height() > maximum_size.height()))
            image = image.scaled(maximum_size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return image;
    } catch (const std::exception& failure) {
        if (error) *error = failure.what();
        return {};
    }
}

std::optional<TiffImageDecoder::Metadata> TiffImageDecoder::read_metadata(const QString& path)
{
    try {
        Input input(path);
        auto tiff = open_tiff(input);
        select_primary_page(tiff.get());
        std::uint64_t gps = 0;
        const bool has_gps = TIFFGetField(tiff.get(), TIFFTAG_GPSIFD, &gps) != 0;
        Metadata result;
        read_dates(tiff.get(), result);
        if (has_gps && TIFFReadGPSDirectory(tiff.get(), gps)) {
            result.latitude = gps_coordinate(tiff.get(), GPSTAG_LATITUDE, GPSTAG_LATITUDEREF, 'N', 'S', kLatitudeLimit);
            result.longitude = gps_coordinate(tiff.get(), GPSTAG_LONGITUDE, GPSTAG_LONGITUDEREF, 'E', 'W', kLongitudeLimit);
        }
        return result;
    } catch (const std::exception& error) {
        if (auto logger = Logger::get_logger("core_logger")) logger->debug("TIFF metadata unavailable for '{}': {}", path.toStdString(), error.what());
        return {};
    }
}

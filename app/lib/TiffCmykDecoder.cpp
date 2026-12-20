#include "TiffCmykDecoder.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
constexpr std::uint16_t kChannels = 4;
constexpr std::uint16_t kSampleBits = 16;
constexpr std::uint64_t kSampleMaximum = 65535;
constexpr std::uint64_t kDisplayMaximum = 255;
constexpr std::uint64_t kConversionDenominator = kSampleMaximum * kSampleMaximum;

struct Layout {
    std::uint32_t width{}, height{};
    std::uint64_t row_bytes{}, plane_bytes{};
    std::uint16_t planes{};
    bool tiled{};
};

std::uint16_t plane_count(TIFF* tiff)
{
    std::uint16_t samples = 0, inks = 0, inkset = 0, planar = 0;
    TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLESPERPIXEL, &samples);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_NUMBEROFINKS, &inks);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_INKSET, &inkset);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_PLANARCONFIG, &planar);
    if (samples != kChannels || inks != kChannels || inkset != INKSET_CMYK ||
        (planar != PLANARCONFIG_CONTIG && planar != PLANARCONFIG_SEPARATE))
        throw std::runtime_error("CMYK16 TIFF preview requires four CMYK samples in contiguous or separate planes.");

    return planar == PLANARCONFIG_SEPARATE ? kChannels : 1;
}

Layout block_layout(TIFF* tiff, const QSize& size, std::uint64_t limit)
{
    Layout result;
    result.tiled = TIFFIsTiled(tiff) != 0;
    result.planes = plane_count(tiff);
    if (result.tiled) {
        TIFFGetField(tiff, TIFFTAG_TILEWIDTH, &result.width);
        TIFFGetField(tiff, TIFFTAG_TILELENGTH, &result.height);
    } else {
        result.width = static_cast<std::uint32_t>(size.width());
        TIFFGetFieldDefaulted(tiff, TIFFTAG_ROWSPERSTRIP, &result.height);
        result.height = std::min(result.height, static_cast<std::uint32_t>(size.height()));
    }
    const auto channels_per_plane = result.planes == 1 ? kChannels : 1;
    result.row_bytes = static_cast<std::uint64_t>(result.width) * sizeof(std::uint16_t) * channels_per_plane;
    if (!result.width || !result.height || !result.row_bytes || result.height > limit / result.row_bytes)
        throw std::runtime_error("CMYK16 TIFF block exceeds the decoder memory limits.");
    result.plane_bytes = result.row_bytes * result.height;
    const auto reported = result.tiled ? TIFFTileSize64(tiff) : TIFFStripSize64(tiff);
    if (reported != result.plane_bytes || result.plane_bytes > limit / result.planes)
        throw std::runtime_error("CMYK16 TIFF plane buffers exceed the decoder memory limits.");
    return result;
}

std::uint16_t sample(const std::vector<std::byte>& buffer, const Layout& layout,
                     std::uint64_t pixel, std::uint16_t channel)
{
    const auto plane_offset = layout.planes == 1 ? 0 : channel * layout.plane_bytes;
    const auto index = layout.planes == 1 ? pixel * kChannels + channel : pixel;
    std::uint16_t value{};
    // TIFFReadEncoded* supplies host-endian, decompressed samples. memcpy also
    // supports byte buffers without relying on alignment or aliasing assumptions.
    std::memcpy(&value, buffer.data() + plane_offset + index * sizeof(value), sizeof(value));
    return value;
}

int display_channel(std::uint16_t ink, std::uint16_t black)
{
    const auto value = (kSampleMaximum - ink) * (kSampleMaximum - black) * kDisplayMaximum;
    return static_cast<int>((value + kConversionDenominator / 2) / kConversionDenominator);
}

void render_block(QImage& image, const std::vector<std::byte>& buffer, const Layout& layout,
                  std::uint32_t left, std::uint32_t top)
{
    const auto width = std::min(layout.width, static_cast<std::uint32_t>(image.width()) - left);
    const auto height = std::min(layout.height, static_cast<std::uint32_t>(image.height()) - top);
    for (std::uint32_t y = 0; y < height; ++y) {
        auto* output = reinterpret_cast<QRgb*>(image.scanLine(static_cast<int>(top + y))) + left;
        for (std::uint32_t x = 0; x < width; ++x) {
            const auto pixel = static_cast<std::uint64_t>(y) * layout.width + x;
            const auto black = sample(buffer, layout, pixel, 3);
            output[x] = qRgb(display_channel(sample(buffer, layout, pixel, 0), black),
                             display_channel(sample(buffer, layout, pixel, 1), black),
                             display_channel(sample(buffer, layout, pixel, 2), black));
        }
    }
}

void read_block(TIFF* tiff, std::vector<std::byte>& buffer, const Layout& layout,
                std::uint32_t left, std::uint32_t top, std::uint64_t expected)
{
    for (std::uint16_t plane = 0; plane < layout.planes; ++plane) {
        auto* destination = buffer.data() + plane * layout.plane_bytes;
        const auto index = layout.tiled ? TIFFComputeTile(tiff, left, top, 0, plane) : TIFFComputeStrip(tiff, top, plane);
        const auto bytes = layout.tiled
            ? TIFFReadEncodedTile(tiff, index, destination, static_cast<tmsize_t>(expected))
            : TIFFReadEncodedStrip(tiff, index, destination, static_cast<tmsize_t>(expected));
        if (bytes < 0 || static_cast<std::uint64_t>(bytes) != expected)
            throw std::runtime_error("CMYK16 TIFF pixel block is damaged or its compression is unavailable.");
    }
}
} // namespace

bool TiffCmykDecoder::accepts(TIFF* tiff)
{
    std::uint16_t photometric = 0, bits = 0;
    TIFFGetFieldDefaulted(tiff, TIFFTAG_PHOTOMETRIC, &photometric);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_BITSPERSAMPLE, &bits);
    return photometric == PHOTOMETRIC_SEPARATED && bits == kSampleBits;
}

QImage TiffCmykDecoder::decode(TIFF* tiff, const QSize& size, std::uint64_t maximum_buffer_bytes)
{
    if (size.isEmpty()) throw std::runtime_error("CMYK16 TIFF image dimensions are invalid.");
    const auto layout = block_layout(tiff, size, maximum_buffer_bytes);
    std::vector<std::byte> buffer(static_cast<std::size_t>(layout.plane_bytes * layout.planes));
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) throw std::runtime_error("Cannot allocate CMYK16 TIFF preview.");
    for (std::uint32_t top = 0; top < static_cast<std::uint32_t>(size.height()); top += layout.height) {
        for (std::uint32_t left = 0; left < static_cast<std::uint32_t>(size.width()); left += layout.width) {
            const auto rows = std::min(layout.height, static_cast<std::uint32_t>(size.height()) - top);
            const auto expected = layout.tiled ? layout.plane_bytes : layout.row_bytes * rows;
            read_block(tiff, buffer, layout, left, top, expected);
            render_block(image, buffer, layout, left, top);
        }
    }
    return image;
}

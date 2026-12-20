#pragma once

#include "Utils.hpp"
#include <QColor>
#include <QByteArray>
#include <QFile>
#include <QtEndian>
#include <tiffio.h>
#include <array>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <vector>

/** @brief Actual encoded TIFF fixtures independent of Qt image-format plugins. */
namespace TiffTestFixtures {
/** @brief Layout and sample policy for one encoded page. */
struct Page {
    std::uint32_t width{2}, height{3};
    std::uint16_t bits{8};
    std::uint16_t photometric{PHOTOMETRIC_RGB};
    std::uint16_t samples{3};
    std::uint16_t orientation{ORIENTATION_TOPLEFT};
    std::uint16_t compression{COMPRESSION_NONE};
    std::uint16_t planar{PLANARCONFIG_CONTIG};
    std::uint16_t sample_format{SAMPLEFORMAT_UINT};
    std::uint32_t rows_per_strip{0}; // Zero uses the full page height.
    int black{0};
    std::uint16_t wide_offset{0}; // Distinct low/high bytes exercise 16-bit byte swapping.
    bool tiled{false};
    bool reduced{false};
    QByteArray profile;
    std::vector<QColor> colors{Qt::red, Qt::green, Qt::blue, Qt::white, Qt::yellow, Qt::cyan};
};

/** @brief Read a fixture pixel, repeating the supplied pattern. @param page Page settings. @param x Column. @param y Row. @return Pixel color. */
inline QColor pixel(const Page& page, std::uint32_t x, std::uint32_t y)
{
    return page.colors.at((static_cast<std::size_t>(y) * page.width + x) % page.colors.size());
}

/** @brief Encode one sample into an unpacked fixture row. @param row Output bytes. @param index Sample index. @param bits Sample depth. @param value Eight-bit display value. @param wide_offset Low-byte precision perturbation for 16-bit samples. */
inline void sample(std::vector<std::uint8_t>& row, std::size_t index, std::uint16_t bits, int value, std::uint16_t wide_offset = 0)
{
    if (bits == 1) { if (value >= 128) row[index / 8] |= static_cast<std::uint8_t>(1 << (7 - index % 8)); }
    else if (bits == 8) row[index] = static_cast<std::uint8_t>(value);
    else if (bits == 16) {
        const auto wide = static_cast<std::uint16_t>(std::min<unsigned>(value * 257 + wide_offset, 65535));
        std::memcpy(row.data() + index * sizeof(wide), &wide, sizeof(wide));
    } else {
        const auto floating = static_cast<float>(value) / 255.0f;
        std::memcpy(row.data() + index * sizeof(floating), &floating, sizeof(floating));
    }
}

/** @brief Produce encoded samples for a row or tile row. @param page Page policy. @param width Encoded row width. @param y Source row. @param plane Separate plane, or zero for contiguous pixels. @param left Source column of a tile. @return Row bytes. */
inline std::vector<std::uint8_t> row(const Page& page, std::uint32_t width, std::uint32_t y, std::uint16_t plane, std::uint32_t left = 0)
{
    const auto channels = page.planar == PLANARCONFIG_SEPARATE ? 1 : page.samples;
    std::vector<std::uint8_t> result((static_cast<std::size_t>(width) * channels * page.bits + 7) / 8);
    for (std::uint32_t x = 0; x < width; ++x) {
        const auto color = pixel(page, (left + x) % page.width, y % page.height);
        std::array<int, 4> values{color.red(), color.green(), color.blue(), color.alpha()};
        if (page.photometric == PHOTOMETRIC_SEPARATED) values = {255 - color.red(), 255 - color.green(), 255 - color.blue(), page.black};
        for (std::uint16_t channel = 0; channel < channels; ++channel) {
            const auto selected = page.planar == PLANARCONFIG_SEPARATE ? plane : channel;
            sample(result, static_cast<std::size_t>(x) * channels + channel, page.bits, values.at(selected), page.wide_offset);
        }
    }
    return result;
}

/** @brief Configure one real TIFF directory. @param tiff Writable handle. @param page Page policy. */
inline void configure(TIFF* tiff, const Page& page)
{
    TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, page.width);
    TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, page.height);
    TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, page.bits);
    TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, page.samples);
    TIFFSetField(tiff, TIFFTAG_SAMPLEFORMAT, page.bits == 32 ? SAMPLEFORMAT_IEEEFP : page.sample_format);
    TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, page.photometric);
    TIFFSetField(tiff, TIFFTAG_ORIENTATION, page.orientation);
    TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, page.planar);
    TIFFSetField(tiff, TIFFTAG_COMPRESSION, page.compression);
    TIFFSetField(tiff, TIFFTAG_SUBFILETYPE, page.reduced ? FILETYPE_REDUCEDIMAGE : 0);
    TIFFSetField(tiff, TIFFTAG_DATETIME, "2020:01:02 03:04:05");
    TIFFSetField(tiff, TIFFTAG_IMAGEDESCRIPTION, "Private TIFF description must not be uploaded");
    if (page.photometric == PHOTOMETRIC_RGB && page.samples == 4) {
        std::uint16_t alpha = EXTRASAMPLE_UNASSALPHA;
        TIFFSetField(tiff, TIFFTAG_EXTRASAMPLES, 1, &alpha);
    }
    if (page.photometric == PHOTOMETRIC_SEPARATED) TIFFSetField(tiff, TIFFTAG_INKSET, INKSET_CMYK);
    if (page.photometric == PHOTOMETRIC_PALETTE) {
        std::array<std::uint16_t, 256> red{}, green{}, blue{};
        red[0] = 65535;
        green[1] = 65535;
        blue[2] = 65535;
        TIFFSetField(tiff, TIFFTAG_COLORMAP, red.data(), green.data(), blue.data());
    }
    if (!page.profile.isEmpty()) TIFFSetField(tiff, TIFFTAG_ICCPROFILE, static_cast<std::uint32_t>(page.profile.size()), page.profile.constData());
}

/** @brief Write every tile and sample plane, including padded image edges. @param tiff Writable handle. @param page Pixel policy. */
inline void write_tiles(TIFF* tiff, const Page& page)
{
    constexpr std::uint32_t tile_edge = 16;
    TIFFSetField(tiff, TIFFTAG_TILEWIDTH, tile_edge);
    TIFFSetField(tiff, TIFFTAG_TILELENGTH, tile_edge);
    const auto planes = page.planar == PLANARCONFIG_SEPARATE ? page.samples : 1;
    for (std::uint16_t plane = 0; plane < planes; ++plane) {
        for (std::uint32_t top = 0; top < page.height; top += tile_edge) {
            for (std::uint32_t left = 0; left < page.width; left += tile_edge) {
                std::vector<std::uint8_t> tile;
                for (std::uint32_t y = 0; y < tile_edge; ++y) {
                    const auto bytes = row(page, tile_edge, top + y, plane, left);
                    tile.insert(tile.end(), bytes.begin(), bytes.end());
                }
                const auto index = TIFFComputeTile(tiff, left, top, 0, plane);
                if (TIFFWriteEncodedTile(tiff, index, tile.data(), tile.size()) < 0)
                    throw std::runtime_error("Cannot encode TIFF tile fixture.");
            }
        }
    }
}

/** @brief Write strip or tile data. @param tiff Writable handle. @param page Pixel policy. */
inline void write_pixels(TIFF* tiff, const Page& page)
{
    if (page.tiled) {
        write_tiles(tiff, page);
        return;
    }
    TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, page.rows_per_strip ? page.rows_per_strip : page.height);
    const auto planes = page.planar == PLANARCONFIG_SEPARATE ? page.samples : 1;
    for (std::uint16_t plane = 0; plane < planes; ++plane) {
        for (std::uint32_t y = 0; y < page.height; ++y) {
            auto bytes = row(page, page.width, y, plane);
            if (TIFFWriteScanline(tiff, bytes.data(), y, plane) < 0) throw std::runtime_error("Cannot encode TIFF row fixture.");
        }
    }
}

/** @brief Write classic TIFF or BigTIFF with one or more encoded pages.
 * @param path Unicode destination. @param pages Encoded page policies. @param big Use BigTIFF offsets. @param big_endian Write big-endian sample and directory data. */
inline void write(const std::filesystem::path& path, const std::vector<Page>& pages = {Page{}}, bool big = false, bool big_endian = false)
{
    const char* mode = big ? (big_endian ? "w8b" : "w8l") : (big_endian ? "wb" : "wl");
#ifdef _WIN32
    TIFF* raw = TIFFOpenW(path.c_str(), mode);
#else
    TIFF* raw = TIFFOpen(Utils::path_to_utf8(path).c_str(), mode);
#endif
    std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(raw, TIFFClose);
    if (!tiff) throw std::runtime_error("Cannot open TIFF fixture.");
    for (const auto& page : pages) {
        configure(tiff.get(), page);
        write_pixels(tiff.get(), page);
        if (!TIFFWriteDirectory(tiff.get())) throw std::runtime_error("Cannot finish TIFF fixture page.");
    }
}

/** @brief Add real EXIF and GPS subdirectories to a saved TIFF or BigTIFF.
 * @param path Encoded fixture. Tests use a southern latitude and an eastern longitude. */
inline void annotate(const std::filesystem::path& path)
{
#ifdef _WIN32
    TIFF* raw = TIFFOpenW(path.c_str(), "r+");
#else
    TIFF* raw = TIFFOpen(Utils::path_to_utf8(path).c_str(), "r+");
#endif
    std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(raw, TIFFClose);
    if (!tiff) throw std::runtime_error("Cannot annotate TIFF fixture.");
    TIFFFreeDirectory(tiff.get());
    TIFFCreateEXIFDirectory(tiff.get());
    TIFFSetField(tiff.get(), EXIFTAG_DATETIMEORIGINAL, "2018:07:08 09:10:11");
    std::uint64_t exif = 0;
    if (!TIFFWriteCustomDirectory(tiff.get(), &exif)) throw std::runtime_error("Cannot write EXIF fixture directory.");
    TIFFFreeDirectory(tiff.get());
    TIFFCreateGPSDirectory(tiff.get());
    const std::array<std::uint8_t, 4> version{2, 3, 0, 0};
    const std::array<double, 3> latitude{10.0, 30.0, 0.0}, longitude{20.0, 15.0, 0.0};
    TIFFSetField(tiff.get(), GPSTAG_VERSIONID, version.data());
    TIFFSetField(tiff.get(), GPSTAG_LATITUDEREF, "S");
    TIFFSetField(tiff.get(), GPSTAG_LATITUDE, latitude.data());
    TIFFSetField(tiff.get(), GPSTAG_LONGITUDEREF, "E");
    TIFFSetField(tiff.get(), GPSTAG_LONGITUDE, longitude.data());
    std::uint64_t gps = 0;
    if (!TIFFWriteCustomDirectory(tiff.get(), &gps)) throw std::runtime_error("Cannot write GPS fixture directory.");
    if (!TIFFSetDirectory(tiff.get(), 0)) throw std::runtime_error("Cannot reload TIFF fixture root.");
    TIFFSetField(tiff.get(), TIFFTAG_EXIFIFD, exif);
    TIFFSetField(tiff.get(), TIFFTAG_GPSIFD, gps);
    if (!TIFFRewriteDirectory(tiff.get())) throw std::runtime_error("Cannot save annotated TIFF fixture.");
}

/** @brief Modify an inline LONG tag in a little-endian classic fixture for negative tests.
 * @param path Fixture path. @param tag Tag to replace. @param value New scalar value. */
inline void replace_long(const std::filesystem::path& path, std::uint16_t tag, std::uint32_t value)
{
    QFile file(QString::fromStdString(Utils::path_to_utf8(path)));
    if (!file.open(QIODevice::ReadWrite)) throw std::runtime_error("Cannot patch TIFF fixture.");
    const auto bytes = file.readAll();
    const auto* data = reinterpret_cast<const uchar*>(bytes.constData());
    const auto offset = qFromLittleEndian<std::uint32_t>(data + 4);
    const auto count = qFromLittleEndian<std::uint16_t>(data + offset);
    for (std::uint16_t index = 0; index < count; ++index) {
        const auto entry = offset + 2 + index * 12;
        if (qFromLittleEndian<std::uint16_t>(data + entry) != tag) continue;
        std::array<uchar, 10> replacement{}; // TIFF entry type (2), count (4), value (4).
        qToLittleEndian(static_cast<std::uint16_t>(TIFF_LONG), replacement.data());
        qToLittleEndian(static_cast<std::uint32_t>(1), replacement.data() + 2);
        qToLittleEndian(value, replacement.data() + 6);
        file.seek(entry + 2);
        if (file.write(reinterpret_cast<const char*>(replacement.data()), replacement.size()) != replacement.size())
            throw std::runtime_error("Cannot replace TIFF fixture tag.");
        return;
    }
    throw std::runtime_error("Missing TIFF fixture tag.");
}
} // namespace TiffTestFixtures

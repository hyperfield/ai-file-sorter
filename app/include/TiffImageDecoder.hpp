#pragma once

#include <QImage>
#include <QSize>
#include <QString>
#include <string>
#include <optional>
#include <vector>

/** @brief Reads bounded TIFF previews and metadata without modifying the source file. */
class TiffImageDecoder {
public:
    /** @brief Capture-date candidates in EXIF precedence order and optional local GPS metadata. */
    struct Metadata {
        std::vector<std::string> capture_dates;
        std::optional<double> latitude;
        std::optional<double> longitude;
    };
    /** @brief Recognize TIFF filename extensions independently of Qt plugins.
     * @param path Image filename. @return True for .tif or .tiff, case-insensitively. */
    static bool accepts(const QString& path);
    /** @brief Decode the first non-thumbnail page of a classic TIFF or BigTIFF.
     * Integer samples up to 16 bits become an 8-bit premultiplied display raster.
     * All eight orientations and supported RGB ICC profiles are applied. Other
     * pages, original bit depth, profiles and metadata stay in the source file.
     * @param path Read-only Unicode source path. @param maximum_size Optional display bounds.
     * @param error Receives a diagnostic for unsupported, oversized or damaged input.
     * @return Oriented sRGB display image, or a null image on failure. */
    static QImage decode(const QString& path, const QSize& maximum_size = {}, std::string* error = nullptr);
    /** @brief Read primary-page metadata by seeking TIFF directories, without decoding pixels or geocoding.
     * @param path Unicode TIFF/BigTIFF path. @return Metadata, or no value if a TIFF handle cannot be read. */
    static std::optional<Metadata> read_metadata(const QString& path);
};

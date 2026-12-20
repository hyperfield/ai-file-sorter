/**
 * @file ImageDecodeUtils.hpp
 * @brief Shared image decoding helpers for analysis and UI thumbnails.
 */
#pragma once

#include <QByteArray>
#include <QImage>
#include <QSize>
#include <QString>

#include <string>

namespace ImageDecodeUtils {

/** @brief Decode display pixels using included TIFF support, Qt, and the WebP fallback.
 * TIFF uses the first non-thumbnail page, applies orientation/RGB profiles, and
 * never rewrites the source. The result is a display preview, not a master-image conversion.
 * @param image_path Source filename. @param max_size Optional preview bounds.
 * @param error Diagnostic on failure. @return Decoded pixels, or a null image. */
QImage decode_image(const QString& image_path, const QSize& max_size = {}, std::string* error = nullptr);

/** @brief Identify formats with a shared decoder suitable for pixel validation.
 * @param image_path Filename whose extension selects TIFF, WebP or an available Qt reader.
 * @return True when failed shared decoding proves that content is unreadable.
 */
bool supports_content_validation(const QString& image_path);

/** @brief Require readable image pixels before analysis or applying a saved review.
 * @param image_path Read-only source image path.
 * @throws std::runtime_error If the shared decoder cannot read the image.
 */
void require_readable_image(const QString& image_path);

/**
 * @brief Compatibility entry point for the shared TIFF/Qt/WebP image decoder.
 * @param image_path Absolute or relative path to the image file.
 * @param max_size Optional maximum size for the decoded image; invalid values keep original size.
 * @param error Receives a human-readable failure reason when decoding fails.
 * @return Decoded image, or a null image on failure.
 */
QImage decode_image_with_webp_fallback(const QString& image_path,
                                       const QSize& max_size = QSize(),
                                       std::string* error = nullptr);

/**
 * @brief Encode a decoded image as PNG bytes.
 * @param image Image to encode.
 * @param png_bytes Destination buffer for encoded PNG data.
 * @return True when encoding succeeds.
 */
bool encode_image_as_png_bytes(const QImage& image, QByteArray& png_bytes);

} // namespace ImageDecodeUtils

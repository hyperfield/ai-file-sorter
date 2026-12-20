#pragma once

#include <QImage>
#include <QSize>
#include <cstdint>
#include <tiffio.h>

/** @brief Bounded, unmanaged CMYK16 display conversion for libtiff's missing RGBA path. */
namespace TiffCmykDecoder {
/** @brief Identify 16-bit separated-color TIFF pages.
 * @param tiff Open TIFF positioned at the selected page.
 * @return True when the page needs the CMYK16 conversion path.
 */
bool accepts(TIFF* tiff);

/** @brief Decode four unsigned CMYK channels from strips or tiles into opaque display RGB.
 * @param tiff Read-only TIFF positioned at the selected page.
 * @param size Positive image dimensions already checked against the raster limit.
 * @param maximum_buffer_bytes Aggregate decoded block-buffer limit, including all planes.
 * @return Full-size display raster; the caller applies orientation and profile policy.
 * @throws std::runtime_error For unsupported inks/layouts, damaged blocks, or allocation limits.
 */
QImage decode(TIFF* tiff, const QSize& size, std::uint64_t maximum_buffer_bytes);
}

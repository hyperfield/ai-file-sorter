#pragma once

class QProgressBar;

/** @brief Shared appearance for model and backend download progress bars. */
namespace DownloadProgressStyle {

/**
 * @brief Configures a download bar with the application's platform styling and dimensions.
 * @param bar Progress bar to initialize with a zero-to-one-hundred range.
 */
void configure(QProgressBar* bar);

} // namespace DownloadProgressStyle

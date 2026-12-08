#include "DownloadProgressStyle.hpp"

#include <QProgressBar>
#include <QSizePolicy>

#include <algorithm>

void DownloadProgressStyle::configure(QProgressBar* bar)
{
    if (!bar) {
        return;
    }
    constexpr int kProgressMaximum = 100;
    constexpr int kWidthMultiplier = 3;
    constexpr int kFallbackWidth = 120;
    constexpr int kMinimumHeight = 12;
    bar->setRange(0, kProgressMaximum);
    bar->setValue(0);
    bar->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    const QSize hint = bar->sizeHint();
    const int base_width = hint.width() > 0 ? hint.width() : kFallbackWidth;
    const int base_height = hint.height() > 0 ? hint.height() : std::max(kMinimumHeight, bar->fontMetrics().height());
    bar->setFixedWidth(base_width * kWidthMultiplier);
    bar->setFixedHeight(base_height);
#ifdef __APPLE__
    bar->setTextVisible(false);
    bar->setStyleSheet(QStringLiteral(
        "QProgressBar {"
        " border: 1px solid #d0d0d0;"
        " border-radius: 4px;"
        " background: #f4f4f4;"
        " }"
        "QProgressBar::chunk {"
        " background-color: #0a84ff;"
        " border-radius: 3px;"
        " }"));
#endif
}

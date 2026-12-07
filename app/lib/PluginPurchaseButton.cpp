#include "PluginPurchaseButton.hpp"

#include "PluginBuildConfig.hpp"

#include <QColor>
#include <QDesktopServices>
#include <QIcon>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPointF>
#include <QSize>

namespace {

constexpr int kObtainButtonMinimumWidth = 96;
constexpr int kGetItIconSide = 18;
constexpr double kGetItIconStrokeWidth = 2.2;

QIcon get_it_button_icon()
{
    auto draw_icon = [](const QColor& color) {
        QPixmap pixmap(kGetItIconSide, kGetItIconSide);
        pixmap.fill(Qt::transparent);

        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(QPen(color, kGetItIconStrokeWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawLine(QPointF(9.0, 2.5), QPointF(9.0, 10.0));
        painter.drawLine(QPointF(5.0, 6.8), QPointF(9.0, 10.8));
        painter.drawLine(QPointF(13.0, 6.8), QPointF(9.0, 10.8));
        painter.drawLine(QPointF(4.5, 14.5), QPointF(13.5, 14.5));
        return pixmap;
    };

    QIcon icon;
    icon.addPixmap(draw_icon(Qt::white), QIcon::Normal);
    icon.addPixmap(draw_icon(QColor(245, 247, 250)), QIcon::Active);
    icon.addPixmap(draw_icon(QColor(160, 170, 180)), QIcon::Disabled);
    return icon;
}

QString get_it_button_style_sheet()
{
    return QStringLiteral(
        "QPushButton {"
        "  background-color: #0b67c2;"
        "  color: white;"
        "  border: 1px solid #075aa9;"
        "  border-radius: 4px;"
        "  padding: 4px 12px;"
        "  font-weight: 600;"
        "}"
        "QPushButton:hover {"
        "  background-color: #075aa9;"
        "}"
        "QPushButton:pressed {"
        "  background-color: #064b8d;"
        "}"
        "QPushButton:disabled {"
        "  background-color: #eceff3;"
        "  color: #8a929d;"
        "  border-color: #d5dbe3;"
        "}");
}

} // namespace

PluginPurchaseButton::PluginPurchaseButton(QWidget* parent)
    : QPushButton(parent), get_it_icon_(get_it_button_icon())
{
    setMinimumWidth(kObtainButtonMinimumWidth);
    setIconSize(QSize(kGetItIconSide, kGetItIconSide));
    setStyleSheet(get_it_button_style_sheet());
    set_plugin_page({}, false, false);
    connect(this, &QPushButton::clicked, this, &PluginPurchaseButton::open_plugin_page);
}

void PluginPurchaseButton::set_plugin_page(const QString& page_url, bool show_read_more, bool busy)
{
    page_url_ = QUrl(page_url.trimmed());
    setText(show_read_more ? tr("Read more") : tr("Get It"));
    setIcon(show_read_more ? QIcon() : get_it_icon_);
    const bool available = PluginBuildConfig::commercial_plugin_actions_enabled() && !page_url_.isEmpty();
    setVisible(available);
    setEnabled(available && !busy);
}

void PluginPurchaseButton::open_plugin_page()
{
    if (isEnabled() && !page_url_.isEmpty()) {
        QDesktopServices::openUrl(page_url_);
    }
}

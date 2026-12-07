#pragma once

#include <QCoreApplication>
#include <QIcon>
#include <QPushButton>
#include <QUrl>

/**
 * @brief Provides the shared purchase and information link button for plugin managers.
 */
class PluginPurchaseButton : public QPushButton {
    Q_DECLARE_TR_FUNCTIONS(PluginPurchaseButton)

public:
    /**
     * @brief Constructs a hidden purchase button with the standard plugin styling.
     * @param parent Optional parent widget.
     */
    explicit PluginPurchaseButton(QWidget* parent = nullptr);

    /**
     * @brief Updates the link, caption, and availability for the selected plugin.
     * @param page_url Purchase or information page; an empty value hides the button.
     * @param show_read_more True when the plugin is already licensed or installed for free.
     * @param busy True while plugin operations prevent opening the link.
     */
    void set_plugin_page(const QString& page_url, bool show_read_more, bool busy);

private:
    /**
     * @brief Opens the selected plugin page in the system browser when available.
     */
    void open_plugin_page();

    QUrl page_url_;
    QIcon get_it_icon_;
};

#include <catch2/catch_test_macros.hpp>

#include "StoragePluginDialog.hpp"
#include "FolderStructurePluginDialog.hpp"
#include "PluginsDialog.hpp"
#include "StoragePluginManager.hpp"
#include "StoragePluginManifest.hpp"
#include "PluginBuildConfig.hpp"
#include "PluginPurchaseButton.hpp"
#include "TestHelpers.hpp"

#include <QApplication>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDesktopServices>
#include <QEventLoop>
#include <QKeyEvent>
#include <QPushButton>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTreeWidget>

#include <fmt/format.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

namespace {

#ifndef AIFS_STORAGE_PLUGIN_STUB_NAME
#define AIFS_STORAGE_PLUGIN_STUB_NAME "aifs_storage_plugin_stub"
#endif

std::filesystem::path storage_plugin_stub_path()
{
    return std::filesystem::path(QCoreApplication::applicationDirPath().toStdString()) /
           AIFS_STORAGE_PLUGIN_STUB_NAME;
}

QTreeWidgetItem* find_plugin_item(QTreeWidget* plugin_list, const QString& plugin_id)
{
    if (!plugin_list) {
        return nullptr;
    }
    for (int row = 0; row < plugin_list->topLevelItemCount(); ++row) {
        auto* item = plugin_list->topLevelItem(row);
        if (item && item->data(0, Qt::UserRole).toString() == plugin_id) {
            return item;
        }
    }
    return nullptr;
}

/** @brief Records system-browser requests without opening a browser or loading a page. */
class PluginPageUrlRecorder final : public QTextBrowser {
public:
    PluginPageUrlRecorder()
    {
        QDesktopServices::setUrlHandler(QStringLiteral("https"), this, "setSource");
    }

    ~PluginPageUrlRecorder() override
    {
        QDesktopServices::unsetUrlHandler(QStringLiteral("https"));
    }

    QUrl opened_url;
    int opened_pages{0};

protected:
    void doSetSource(const QUrl& url, QTextDocument::ResourceType) override
    {
        opened_url = url;
        ++opened_pages;
    }
};

} // namespace

TEST_CASE("Plugin purchase buttons follow selection license and busy state", "[plugin-purchase]")
{
    QtAppContext qt;
    PluginPageUrlRecorder browser;
    PluginPurchaseButton button;
    CHECK(button.isHidden());
    CHECK_FALSE(button.isEnabled());

    const QUrl purchase_url(QStringLiteral("https://plugins.example.invalid/buy"));
    button.set_plugin_page(purchase_url.toString(), false, false);
    if (!PluginBuildConfig::commercial_plugin_actions_enabled()) {
        CHECK(button.isHidden());
        CHECK_FALSE(button.isEnabled());
        button.click();
        CHECK(browser.opened_pages == 0);
        return;
    }

    CHECK_FALSE(button.isHidden());
    CHECK(button.isEnabled());
    CHECK(button.text() == QStringLiteral("Get It"));
    CHECK_FALSE(button.icon().isNull());
    button.click();
    CHECK(browser.opened_url == purchase_url);
    CHECK(browser.opened_pages == 1);

    button.set_plugin_page(purchase_url.toString(), false, true);
    CHECK_FALSE(button.isHidden());
    CHECK_FALSE(button.isEnabled());
    button.click();
    CHECK(browser.opened_pages == 1);

    const QUrl information_url(QStringLiteral("https://plugins.example.invalid/other-plugin"));
    button.set_plugin_page(information_url.toString(), true, false);
    CHECK(button.isEnabled());
    CHECK(button.text() == QStringLiteral("Read more"));
    CHECK(button.icon().isNull());
    button.click();
    CHECK(browser.opened_url == information_url);
    CHECK(browser.opened_pages == 2);

    button.set_plugin_page(QStringLiteral("   "), false, false);
    CHECK(button.isHidden());
    CHECK_FALSE(button.isEnabled());
    button.click();
    CHECK(browser.opened_pages == 2);

    StoragePluginDialog empty_dialog(nullptr);
    auto* empty_button = empty_dialog.findChild<QPushButton*>(QStringLiteral("obtainStoragePlugin"));
    REQUIRE(empty_button);
    CHECK(empty_button->isHidden());
    CHECK_FALSE(empty_button->isEnabled());
}

TEST_CASE("PluginsDialog preserves both manager layouts and closes from either tab", "[plugins-dialog]")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt;
    for (const int tab_index : {0, 1}) {
        for (const bool use_escape : {false, true}) {
            DYNAMIC_SECTION("tab " << tab_index << ", escape " << use_escape) {
                PluginsDialog dialog(nullptr, nullptr);
                auto* tabs = dialog.findChild<QTabWidget*>();
                REQUIRE(tabs != nullptr);
                REQUIRE(tabs->count() == 2);
                CHECK(dynamic_cast<FolderStructurePluginDialog*>(tabs->widget(0)) != nullptr);
                CHECK(dynamic_cast<StoragePluginDialog*>(tabs->widget(1)) != nullptr);
                REQUIRE(tabs->widget(0)->findChild<QTreeWidget*>() != nullptr);
                REQUIRE(tabs->widget(1)->findChild<QTreeWidget*>() != nullptr);
                CHECK(tabs->widget(0)->findChild<QTreeWidget*>()->columnCount() == 4);
                CHECK(tabs->widget(1)->findChild<QTreeWidget*>()->columnCount() == 2);

                dialog.show();
                CHECK(tabs->currentIndex() == 0);
                tabs->setCurrentIndex(tab_index);
                QApplication::processEvents();
                auto* page = tabs->currentWidget();
                CHECK(page->isVisible());
                CHECK_FALSE(page->isWindow());
                CHECK(page->window() == &dialog);

                if (use_escape) {
                    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
                    QApplication::sendEvent(page, &escape);
                } else {
                    auto* buttons = page->findChild<QDialogButtonBox*>();
                    REQUIRE(buttons != nullptr);
                    auto* close = buttons->button(QDialogButtonBox::Close);
                    REQUIRE(close != nullptr);
                    close->click();
                }
                CHECK_FALSE(dialog.isVisible());
                CHECK(dialog.result() == (use_escape ? QDialog::Rejected : QDialog::Accepted));
            }
        }
    }
}

TEST_CASE("PluginsDialog translates its title and both tabs", "[plugins-dialog][ui-translations]")
{
    QtAppContext qt;
    TranslationManager::instance().set_language(Language::French);
    PluginsDialog dialog(nullptr, nullptr);
    CHECK(dialog.windowTitle() == QStringLiteral("Gérer les plugins"));
    auto* tabs = dialog.findChild<QTabWidget*>();
    REQUIRE(tabs != nullptr);
    REQUIRE(tabs->count() == 2);
    CHECK(tabs->tabText(0) == QStringLiteral("Plugins de structure de dossiers"));
    CHECK(tabs->tabText(1) == QStringLiteral("Plugins de stockage"));
    TranslationManager::instance().set_language(Language::English);
}

TEST_CASE("French storage plugin dialog uses its extracted translation context", "[ui-translations][localization-gaps]")
{
    QtAppContext qt;
    TranslationManager::instance().set_language(Language::French);
    StoragePluginDialog dialog(nullptr);
    CHECK(dialog.windowTitle() == QCoreApplication::translate("StoragePluginDialog", "Manage Storage Plugins"));
    CHECK(dialog.windowTitle() != "Manage Storage Plugins");
    auto* plugins = dialog.findChild<QTreeWidget*>();
    REQUIRE(plugins);
    CHECK(plugins->headerItem()->text(1) == QCoreApplication::translate("StoragePluginDialog", "Action"));
    auto* activate = dialog.findChild<QPushButton*>(QStringLiteral("activateStoragePluginLicense"));
    REQUIRE(activate);
    CHECK(activate->text() == QStringLiteral("Activer la licence..."));
    for (auto* button : dialog.findChildren<QPushButton*>()) {
        CHECK(button->text() != "Install");
        CHECK(button->text() != "Uninstall");
        CHECK(button->text() != "Check for updates");
        CHECK(button->text() != "Get It");
    }
    TranslationManager::instance().set_language(Language::English);
}

TEST_CASE("StoragePluginDialog refreshes plugin metadata on open and shows update actions")
{
    if (!PluginBuildConfig::remote_catalogs_enabled()) {
        SUCCEED("Remote plugin catalogs are disabled for this build.");
        return;
    }

    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    EnvVarGuard catalog_guard("AI_FILE_SORTER_STORAGE_PLUGIN_CATALOG_URL",
                              std::string("https://plugins.example.invalid/storage/catalog.json"));
    QtAppContext qt;
    TempDir config_dir;

    const auto manifest_dir =
        StoragePluginManager::manifest_directory_for_config_dir(config_dir.path().string());
    std::filesystem::create_directories(manifest_dir);

    const auto stub_path = storage_plugin_stub_path();
    REQUIRE(std::filesystem::exists(stub_path));

    const StoragePluginManifest local_manifest{
        .id = "mockcloud_support",
        .name = "MockCloud Storage Support",
        .description = "Locally installed plugin used to test dialog update actions.",
        .version = "1.0.0",
        .provider_ids = {"mockcloud"},
        .entry_point_kind = "external_process",
        .entry_point = stub_path.string()
    };
    REQUIRE(save_storage_plugin_manifest_to_file(local_manifest,
                                                 manifest_dir / "mockcloud_support.json"));

    const auto current_platform = storage_plugin_current_platform();
    const auto current_architecture = storage_plugin_current_architecture();
    const std::string catalog_url = "https://plugins.example.invalid/storage/catalog.json";
    const std::string catalog_json = fmt::format(R"json({{
  "plugins": [
    {{
      "id": "mockcloud_support",
      "name": "MockCloud Storage Support",
      "description": "Catalog-delivered update for the installed mock plugin.",
      "version": "2.0.0",
      "provider_ids": ["mockcloud"],
      "platforms": ["{}"],
      "architectures": ["{}"],
      "remote_manifest_url": "https://plugins.example.invalid/storage/mockcloud/manifest.json",
      "entry_point_kind": "external_process",
      "entry_point": "mockcloud_plugin"
    }}
  ]
}})json",
                                               current_platform,
                                               current_architecture);

    auto download_fn = [catalog_url, catalog_json](const std::string& url,
                                                   const std::filesystem::path& destination,
                                                   StoragePluginPackageFetcher::ProgressCallback,
                                                   StoragePluginPackageFetcher::CancelCheck) {
        std::filesystem::create_directories(destination.parent_path());
        std::ofstream out(destination, std::ios::binary | std::ios::trunc);
        if (url == catalog_url) {
            out << catalog_json;
            return;
        }
        throw std::runtime_error("Unexpected remote plugin URL");
    };

    auto manager = std::make_shared<StoragePluginManager>(config_dir.path().string(), download_fn);
    REQUIRE(manager->install("mockcloud_support"));

    StoragePluginDialog dialog(manager);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!manager->can_update("mockcloud_support") &&
           std::chrono::steady_clock::now() < deadline) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    REQUIRE(manager->can_update("mockcloud_support"));

    auto* plugin_list = dialog.findChild<QTreeWidget*>();
    REQUIRE(plugin_list != nullptr);
    REQUIRE(plugin_list->columnCount() == 2);

    QPushButton* check_updates_button = nullptr;
    for (auto* button : dialog.findChildren<QPushButton*>()) {
        if (button->text() == QStringLiteral("Check for updates")) {
            check_updates_button = button;
            break;
        }
    }
    REQUIRE(check_updates_button != nullptr);

    QTreeWidgetItem* target_item = find_plugin_item(plugin_list, QStringLiteral("mockcloud_support"));
    REQUIRE(target_item != nullptr);

    QWidget* action_widget = nullptr;
    while (std::chrono::steady_clock::now() < deadline) {
        target_item = find_plugin_item(plugin_list, QStringLiteral("mockcloud_support"));
        if (target_item) {
            action_widget = plugin_list->itemWidget(target_item, 1);
            if (action_widget) {
                break;
            }
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE(action_widget != nullptr);

    QPushButton* update_button = nullptr;
    for (auto* button : action_widget->findChildren<QPushButton*>()) {
        if (button->text() == QStringLiteral("Update")) {
            update_button = button;
            break;
        }
    }
    REQUIRE(update_button != nullptr);
}

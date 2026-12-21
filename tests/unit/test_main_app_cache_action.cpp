#include <catch2/catch_test_macros.hpp>

#include "MainApp.hpp"
#include "MainAppTestAccess.hpp"
#include "FolderStructurePluginDialog.hpp"
#include "PluginsDialog.hpp"
#include "Settings.hpp"
#include "StoragePluginDialog.hpp"
#include "TestHelpers.hpp"

#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QTabWidget>
#include <QTimer>

#include <filesystem>

#ifndef _WIN32
TEST_CASE("Settings maintenance actions stay separate and follow analysis state")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt_context;

    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    REQUIRE(settings.save());

    MainApp window(settings, /*development_mode=*/false);

    QAction* clear_cache_action = MainAppTestAccess::clear_cache_action(window);
    QAction* reset_learning_action = MainAppTestAccess::reset_learning_action(window);
    QMenu* settings_menu = MainAppTestAccess::settings_menu(window);

    REQUIRE(clear_cache_action != nullptr);
    REQUIRE(reset_learning_action != nullptr);
    REQUIRE(settings_menu != nullptr);
    REQUIRE_FALSE(settings_menu->actions().isEmpty());
    CHECK(settings_menu->actions().back() == clear_cache_action);
    CHECK(settings_menu->actions().contains(reset_learning_action));
    CHECK(settings_menu->actions().indexOf(reset_learning_action) <
          settings_menu->actions().indexOf(clear_cache_action));
    CHECK(clear_cache_action->isEnabled());
    CHECK(reset_learning_action->isEnabled());

    MainAppTestAccess::set_analysis_in_progress(window, true);
    CHECK_FALSE(clear_cache_action->isEnabled());
    CHECK_FALSE(reset_learning_action->isEnabled());

    MainAppTestAccess::set_analysis_in_progress(window, false);
    CHECK(clear_cache_action->isEnabled());
    CHECK(reset_learning_action->isEnabled());
}

#endif

TEST_CASE("Plugins menu opens both plugin managers through one public action", "[plugins-menu]")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt_context;

    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());
    EnvVarGuard catalog_guard("AI_FILE_SORTER_STORAGE_PLUGIN_CATALOG_URL",
                              std::string("http://127.0.0.1:1/catalog.json"));
    EnvVarGuard folder_catalog_guard("AI_FILE_SORTER_FOLDER_STRUCTURE_PLUGIN_CATALOG_URL", " ");

    Settings settings;
    settings.set_language(Language::English);
    REQUIRE(settings.save());

    for (const bool development_mode : {false, true}) {
        DYNAMIC_SECTION("development mode " << development_mode) {
            MainApp window(settings, development_mode);
            auto* menu = MainAppTestAccess::plugins_menu(window);
            auto* action = MainAppTestAccess::manage_plugins_action(window);
            REQUIRE(menu != nullptr);
            REQUIRE(action != nullptr);
            CHECK(menu->menuAction()->isVisible());
            REQUIRE(menu->actions().size() == 1);
            CHECK(menu->actions().front() == action);
            CHECK(action->text() == QStringLiteral("Manage plugins"));
            CHECK(action->isVisible());
            CHECK(action->isEnabled());

            bool plugins_dialog_opened = false;
            QTimer::singleShot(0, &window, [&plugins_dialog_opened]() {
                auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                CHECK(dialog != nullptr);
                if (dialog) {
                    plugins_dialog_opened = dynamic_cast<PluginsDialog*>(dialog) != nullptr;
                    auto* tabs = dialog->findChild<QTabWidget*>();
                    CHECK(tabs != nullptr);
                    if (tabs && tabs->count() == 2) {
                        CHECK(dynamic_cast<FolderStructurePluginDialog*>(tabs->widget(0)) != nullptr);
                        CHECK(dynamic_cast<StoragePluginDialog*>(tabs->widget(1)) != nullptr);
                        tabs->setCurrentIndex(1);
                        CHECK(tabs->currentWidget()->isVisible());
                    }
                    CHECK((tabs && tabs->count() == 2));
                    dialog->accept();
                }
            });
            action->trigger();
            QApplication::processEvents();
            CHECK(plugins_dialog_opened);
        }
    }
}

#ifndef _WIN32
TEST_CASE("Tests menu is only available in test mode")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt_context;

    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    REQUIRE(settings.save());

    MainApp public_window(settings, /*development_mode=*/false);
    CHECK(MainAppTestAccess::test_menu(public_window) == nullptr);
    CHECK(MainAppTestAccess::run_large_whitelist_llm_test_action(public_window) == nullptr);

    MainApp test_window(settings, /*development_mode=*/true, /*test_mode=*/true);
    REQUIRE(MainAppTestAccess::test_menu(test_window) != nullptr);
    REQUIRE(MainAppTestAccess::run_large_whitelist_llm_test_action(test_window) != nullptr);
    CHECK(MainAppTestAccess::test_menu(test_window)->menuAction()->isVisible());
    CHECK(MainAppTestAccess::run_large_whitelist_llm_test_action(test_window)->isEnabled());

    MainAppTestAccess::set_analysis_in_progress(test_window, true);
    CHECK_FALSE(MainAppTestAccess::run_large_whitelist_llm_test_action(test_window)->isEnabled());
}

TEST_CASE("Test mode can use an isolated runtime data directory")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt_context;

    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    REQUIRE(settings.save());

    const std::filesystem::path test_profile = temp.path() / "test_mode_profile";
    MainApp test_window(settings,
                        /*development_mode=*/true,
                        /*test_mode=*/true,
                        test_profile.string());

    CHECK(std::filesystem::exists(test_profile / "whitelists.ini"));
    CHECK_FALSE(std::filesystem::exists(temp.path() / "whitelists.ini"));
}
#endif

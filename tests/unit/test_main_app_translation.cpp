#include <catch2/catch_test_macros.hpp>
#include "MainAppHelpActions.hpp"
#include "MainApp.hpp"
#include "ContentSizedPushButton.hpp"
#include "MainAppTestAccess.hpp"
#include "TestHelpers.hpp"
#include "TranslationManager.hpp"
#include "WhatsNewContent.hpp"
#include "Language.hpp"
#include "Logger.hpp"
#include <app_version.hpp>

#include <QMenu>
#include <QAction>
#include <algorithm>
#include <QActionGroup>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QPushButton>
#include <QStyleFactory>
#include <QStyleOptionButton>

#include <set>
#include <memory>
#include <vector>

namespace {
void settle_button_layout()
{
    QApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    QApplication::processEvents();
}

void check_button_caption_space(const QPushButton& button)
{
    QStyleOptionButton option;
    option.initFrom(&button);
    option.text = button.text();
    option.icon = button.icon();
    option.iconSize = button.iconSize();
    const auto contents = button.style()->subElementRect(QStyle::SE_PushButtonContents, &option, &button);
    constexpr int kQtIconTextGap = 4;
    const int icon_width = option.icon.isNull() ? 0 : option.iconSize.width() + kQtIconTextGap;
    const int text_width = option.fontMetrics.size(Qt::TextShowMnemonic, option.text).width();
    const int padding = contents.width() - icon_width - text_width;
    CAPTURE(button.text().toStdString(), button.width(), button.sizeHint().width(), padding,
            option.fontMetrics.height(), button.style()->objectName().toStdString());
    CHECK(padding >= 2 * option.fontMetrics.height());
    CHECK(button.width() >= button.minimumSizeHint().width());
    CHECK(button.minimumWidth() == 0);
    CHECK(button.maximumWidth() == QWIDGETSIZE_MAX);
}
} // namespace

TEST_CASE("Settings menu reflects and toggles undo verification", "[undo-runs]")
{
    QtAppContext qt;
    TempDir config, source;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_language(Language::English);
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(source.path().string());
    settings.set_verify_undo_contents(true);
    REQUIRE(settings.save());
    MainApp window(settings, false, true);
    auto* menu = MainAppTestAccess::settings_menu(window);
    REQUIRE(menu);
    const auto actions = menu->actions();
    const auto option = std::find_if(actions.begin(), actions.end(), [](const QAction* action) {
        return action->text() == QStringLiteral("Verify file contents for undo (slow)");
    });
    REQUIRE(option != actions.end());
    REQUIRE((*option)->isCheckable());
    CHECK((*option)->isChecked());
    (*option)->trigger();
    CHECK_FALSE(settings.get_verify_undo_contents());
    (*option)->trigger();
    CHECK(settings.get_verify_undo_contents());
}

TEST_CASE("Main window actions retain space around translated captions", "[translated-sizing]")
{
    QtAppContext qt;
    TempDir config, source;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_language(Language::English);
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(source.path().string());
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    REQUIRE(settings.save());
    MainApp window(settings, false, true);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.resize(1600, 900);
    window.show();
    auto* rules = window.findChild<QPushButton*>(QStringLiteral("sortingRulesButton"));
    REQUIRE(rules);
    const std::vector<QPushButton*> buttons{rules, MainAppTestAccess::browse_button(window),
        MainAppTestAccess::destination_browse_button(window),
        MainAppTestAccess::create_folder_structure_button(window), MainAppTestAccess::analyze_button(window)};
    const auto base_font = window.font();
    const auto languages = TranslationManager::instance().available_languages();
    for (const double scale : {1.0, 1.5}) {
        auto font = base_font;
        font.setPointSizeF((base_font.pointSizeF() > 0 ? base_font.pointSizeF() : 9.0) * scale);
        window.setFont(font);
        std::set<int> rules_widths;
        int english_width = 0;
        for (const auto& language : languages) {
            TranslationManager::instance().set_language(language.id);
            MainAppTestAccess::trigger_retranslate(window);
            settle_button_layout();
            rules_widths.insert(rules->width());
            if (language.id == Language::English) english_width = rules->width();
            for (auto* button : buttons) {
                REQUIRE(button);
                CAPTURE(language.code.toStdString(), scale);
                check_button_caption_space(*button);
            }
        }
        CHECK(rules_widths.size() > 1);
        TranslationManager::instance().set_language(Language::English);
        MainAppTestAccess::trigger_retranslate(window);
        settle_button_layout();
        CHECK(rules->width() == english_width);
    }
}

TEST_CASE("Content-sized buttons update their minimum for text fonts icons and styles", "[translated-sizing]")
{
    QtAppContext qt;
    for (const auto& style_name : QStyleFactory::keys()) {
        DYNAMIC_SECTION(style_name.toStdString()) {
            std::unique_ptr<QStyle> style(QStyleFactory::create(style_name));
            REQUIRE(style);
            std::unique_ptr<QStyle> alternate(QStyleFactory::create(
                style_name.compare("Fusion", Qt::CaseInsensitive) == 0 ? "Windows" : "Fusion"));
            REQUIRE(alternate);
            QWidget host;
            host.setAttribute(Qt::WA_DontShowOnScreen);
            auto* layout = new QHBoxLayout(&host);
            auto* button = new ContentSizedPushButton(QString::fromUtf8("Règles de tri..."), &host);
            QPushButton* abstract_button = button;
            button->setStyle(style.get());
            button->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            layout->addStretch();
            layout->addWidget(button);
            host.show();
            settle_button_layout();
            const auto initial = button->minimumSizeHint();
            check_button_caption_space(*button);
            abstract_button->setText(QString::fromUtf8("Règles de tri pour les images et les documents..."));
            settle_button_layout();
            CHECK(button->minimumSizeHint().width() > initial.width());
            check_button_caption_space(*button);
            abstract_button->setText(QString::fromUtf8("Règles de tri..."));
            settle_button_layout();
            CHECK(button->minimumSizeHint() == initial);
            const auto original_font = button->font();
            auto large_font = original_font;
            large_font.setPointSizeF((large_font.pointSizeF() > 0 ? large_font.pointSizeF() : 9.0) * 2);
            button->setFont(large_font);
            settle_button_layout();
            CHECK(button->minimumSizeHint().width() > initial.width());
            check_button_caption_space(*button);
            button->setFont(original_font);
            abstract_button->setIcon(style->standardIcon(QStyle::SP_FileDialogDetailedView));
            abstract_button->setIconSize(QSize(initial.height(), initial.height()));
            settle_button_layout();
            const auto with_icon = button->minimumSizeHint();
            CHECK(with_icon.width() > initial.width());
            check_button_caption_space(*button);
            abstract_button->setIconSize(QSize(initial.height() * 2, initial.height() * 2));
            settle_button_layout();
            CHECK(button->minimumSizeHint().width() > with_icon.width());
            check_button_caption_space(*button);
            abstract_button->setIcon(QIcon());
            settle_button_layout();
            CHECK(button->minimumSizeHint() == initial);
            button->setStyle(alternate.get());
            settle_button_layout();
            check_button_caption_space(*button);
            button->setStyle(style.get());
            settle_button_layout();
            CHECK(button->minimumSizeHint() == initial);
            host.resize(1, 1);
            settle_button_layout();
            check_button_caption_space(*button);
        }
    }
}

TEST_CASE("MainApp loads default settings without registered application loggers") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt_context;
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    struct RestoreLoggers {
        std::shared_ptr<spdlog::logger> core = spdlog::get("core_logger");
        std::shared_ptr<spdlog::logger> ui = spdlog::get("ui_logger");
        ~RestoreLoggers() {
            spdlog::drop("core_logger");
            spdlog::drop("ui_logger");
            if (core) spdlog::register_logger(core);
            if (ui) spdlog::register_logger(ui);
        }
    } restore_loggers;
    spdlog::drop("core_logger");
    spdlog::drop("ui_logger");
    Settings settings;
    REQUIRE_FALSE(settings.load());
    settings.set_language(Language::English);
    MainApp window(settings, /*development_mode=*/false, /*test_mode=*/true);
    CHECK(MainAppTestAccess::analyze_button_text(window) == QStringLiteral("Analyze folder"));
    CHECK_FALSE(spdlog::get("core_logger"));
    CHECK_FALSE(spdlog::get("ui_logger"));
}

TEST_CASE("MainApp retranslate reflects language changes") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt_context;

    Settings settings;
    settings.load();

    MainApp window(settings, /*development_mode=*/false);
    struct ExpectedTranslation {
        Language language;
        QString analyze_label;
        QString folder_label;
    };

    const std::vector<ExpectedTranslation> expected = {
        {Language::English, QStringLiteral("Analyze folder"), QStringLiteral("Folder:")},
        {Language::French, QStringLiteral("Analyser le dossier"), QStringLiteral("Dossier :")},
        {Language::German, QStringLiteral("Ordner analysieren"), QStringLiteral("Ordner:")},
        {Language::Hindi, QStringLiteral("फ़ोल्डर का विश्लेषण करें"), QStringLiteral("फ़ोल्डर:")},
        {Language::Italian, QStringLiteral("Analizza cartella"), QStringLiteral("Cartella:")},
        {Language::Swedish, QStringLiteral("Analysera mappen"), QStringLiteral("Mapp:")},
        {Language::Icelandic, QStringLiteral("Greindu möppu"), QStringLiteral("Mappa:")},
        {Language::Norwegian, QStringLiteral("Analyser mappe"), QStringLiteral("Mappe:")},
        {Language::Finnish, QStringLiteral("Analysoi kansio"), QStringLiteral("Kansio:")},
        {Language::Danish, QStringLiteral("Analyser mappe"), QStringLiteral("Mappe:")},
        {Language::Spanish, QStringLiteral("Analizar carpeta"), QStringLiteral("Carpeta:")},
        {Language::Dutch, QStringLiteral("Map analyseren"), QStringLiteral("Map:")},
        {Language::Turkish, QStringLiteral("Klasörü analiz et"), QStringLiteral("Klasör:")},
        {Language::Korean, QStringLiteral("폴더 분석"), QStringLiteral("폴더:")},
        {Language::SimplifiedChinese, QStringLiteral("分析文件夹"), QStringLiteral("文件夹：")}
    };

    for (const auto& entry : expected) {
        settings.set_language(entry.language);
        TranslationManager::instance().set_language(entry.language);
        MainAppTestAccess::trigger_retranslate(window);

        const auto analyze_text = MainAppTestAccess::analyze_button_text(window);
        const auto folder_text = MainAppTestAccess::path_label_text(window);
        CAPTURE(static_cast<int>(entry.language), analyze_text, folder_text);

        REQUIRE(analyze_text == entry.analyze_label);
        REQUIRE(folder_text == entry.folder_label);
    }
}

TEST_CASE("Top-level menu titles are translated for all supported UI languages")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt_context;

    struct ExpectedTranslation {
        Language language;
        QString file_menu;
        QString edit_menu;
        QString view_menu;
        QString settings_menu;
        QString plugins_menu;
        QString development_menu;
        QString tests_menu;
        QString interface_language_menu;
        QString category_language_menu;
    };

    const std::vector<ExpectedTranslation> expected = {
        {Language::English,
         QStringLiteral("&File"),
         QStringLiteral("&Edit"),
         QStringLiteral("&View"),
         QStringLiteral("&Settings"),
         QStringLiteral("&Plugins"),
         QStringLiteral("&Development"),
         QStringLiteral("&Tests"),
         QStringLiteral("Interface &language"),
         QStringLiteral("Category &language")},
        {Language::French,
         QStringLiteral("&Fichier"),
         QStringLiteral("&Édition"),
         QStringLiteral("&Affichage"),
         QStringLiteral("&Paramètres"),
         QStringLiteral("&Plugins"),
         QStringLiteral("&Développement"),
         QStringLiteral("&Tests"),
         QStringLiteral("Langue de l'&interface"),
         QStringLiteral("Langue des &catégories")},
        {Language::German,
         QStringLiteral("&Datei"),
         QStringLiteral("&Bearbeiten"),
         QStringLiteral("&Ansicht"),
         QStringLiteral("&Einstellungen"),
         QStringLiteral("&Plugins"),
         QStringLiteral("&Entwicklung"),
         QStringLiteral("&Tests"),
         QStringLiteral("&Sprache der Benutzeroberfläche"),
         QStringLiteral("&Kategoriesprache")},
        {Language::Hindi,
         QStringLiteral("&फ़ाइल"),
         QStringLiteral("&संपादन"),
         QStringLiteral("&दृश्य"),
         QStringLiteral("&सेटिंग्स"),
         QStringLiteral("&प्लगइन्स"),
         QStringLiteral("&विकास"),
         QStringLiteral("&परीक्षण"),
         QStringLiteral("इंटरफ़ेस &भाषा"),
         QStringLiteral("श्रेणी &भाषा")},
        {Language::Italian,
         QStringLiteral("&File"),
         QStringLiteral("&Modifica"),
         QStringLiteral("&Visualizza"),
         QStringLiteral("&Impostazioni"),
         QStringLiteral("&Plugin"),
         QStringLiteral("&Sviluppo"),
         QStringLiteral("&Test"),
         QStringLiteral("Lingua dell'&interfaccia"),
         QStringLiteral("Lingua delle &categorie")},
        {Language::Swedish,
         QStringLiteral("&Arkiv"),
         QStringLiteral("&Redigera"),
         QStringLiteral("&Visa"),
         QStringLiteral("&Inställningar"),
         QStringLiteral("&Plugins"),
         QStringLiteral("&Utveckling"),
         QStringLiteral("&Tester"),
         QStringLiteral("&Gränssnittsspråk"),
         QStringLiteral("&Kategorispråk")},
        {Language::Icelandic,
         QStringLiteral("&Skrá"),
         QStringLiteral("&Breyta"),
         QStringLiteral("&Skoða"),
         QStringLiteral("&Stillingar"),
         QStringLiteral("&Viðbætur"),
         QStringLiteral("&Þróun"),
         QStringLiteral("&Próf"),
         QStringLiteral("&Tungumál viðmóts"),
         QStringLiteral("&Tungumál flokka")},
        {Language::Norwegian,
         QStringLiteral("&Fil"),
         QStringLiteral("&Rediger"),
         QStringLiteral("&Visning"),
         QStringLiteral("&Innstillinger"),
         QStringLiteral("&Plugins"),
         QStringLiteral("&Utvikling"),
         QStringLiteral("&Tester"),
         QStringLiteral("&Grensesnittspråk"),
         QStringLiteral("&Kategorispråk")},
        {Language::Finnish,
         QStringLiteral("&Tiedosto"),
         QStringLiteral("&Muokkaa"),
         QStringLiteral("&Näytä"),
         QStringLiteral("&Asetukset"),
         QStringLiteral("&Plugins"),
         QStringLiteral("&Kehitys"),
         QStringLiteral("&Testit"),
         QStringLiteral("&Käyttöliittymän kieli"),
         QStringLiteral("&Luokan kieli")},
        {Language::Danish,
         QStringLiteral("&Fil"),
         QStringLiteral("&Rediger"),
         QStringLiteral("&Visning"),
         QStringLiteral("&Indstillinger"),
         QStringLiteral("&Plugins"),
         QStringLiteral("&Udvikling"),
         QStringLiteral("&Tests"),
         QStringLiteral("&Interface sprog"),
         QStringLiteral("&Kategori sprog")},
        {Language::Spanish,
         QStringLiteral("&Archivo"),
         QStringLiteral("&Editar"),
         QStringLiteral("&Ver"),
         QStringLiteral("&Configuración"),
         QStringLiteral("&Plugins"),
         QStringLiteral("&Desarrollo"),
         QStringLiteral("&Pruebas"),
         QStringLiteral("Idioma de la &interfaz"),
         QStringLiteral("Idioma de la &categoría")},
        {Language::Dutch,
         QStringLiteral("&Bestand"),
         QStringLiteral("&Bewerken"),
         QStringLiteral("&Beeld"),
         QStringLiteral("&Instellingen"),
         QStringLiteral("&Plugins"),
         QStringLiteral("&Ontwikkeling"),
         QStringLiteral("&Tests"),
         QStringLiteral("&Interfacetaal"),
         QStringLiteral("&Categorietaal")},
        {Language::Turkish,
         QStringLiteral("&Dosya"),
         QStringLiteral("&Düzen"),
         QStringLiteral("&Görünüm"),
         QStringLiteral("&Ayarlar"),
         QStringLiteral("&Eklentiler"),
         QStringLiteral("&Geliştirme"),
         QStringLiteral("&Testler"),
         QStringLiteral("Arayüz &dili"),
         QStringLiteral("Kategori &dili")},
        {Language::Korean,
         QStringLiteral("&파일"),
         QStringLiteral("&편집"),
         QStringLiteral("&보기"),
         QStringLiteral("&설정"),
         QStringLiteral("&플러그인"),
         QStringLiteral("&개발"),
         QStringLiteral("&테스트"),
         QStringLiteral("인터페이스 &언어"),
         QStringLiteral("분류 &언어")},
        {Language::SimplifiedChinese,
         QStringLiteral("&文件"),
         QStringLiteral("&编辑"),
         QStringLiteral("&视图"),
         QStringLiteral("&设置"),
         QStringLiteral("&插件"),
         QStringLiteral("&开发"),
         QStringLiteral("&测试"),
         QStringLiteral("&界面语言"),
         QStringLiteral("&类别语言")}
    };

    for (const auto& entry : expected) {
        TranslationManager::instance().set_language(entry.language);

        const auto file_menu = QCoreApplication::translate("UiTranslator", "&File");
        const auto edit_menu = QCoreApplication::translate("UiTranslator", "&Edit");
        const auto view_menu = QCoreApplication::translate("UiTranslator", "&View");
        const auto settings_menu = QCoreApplication::translate("UiTranslator", "&Settings");
        const auto plugins_menu = QCoreApplication::translate("UiTranslator", "&Plugins");
        const auto development_menu = QCoreApplication::translate("UiTranslator", "&Development");
        const auto tests_menu = QCoreApplication::translate("UiTranslator", "&Tests");
        const auto interface_language_menu =
            QCoreApplication::translate("UiTranslator", "Interface &language");
        const auto category_language_menu =
            QCoreApplication::translate("UiTranslator", "Category &language");

        CAPTURE(static_cast<int>(entry.language),
                file_menu,
                edit_menu,
                view_menu,
                settings_menu,
                plugins_menu,
                development_menu,
                tests_menu,
                interface_language_menu,
                category_language_menu);

        REQUIRE(file_menu == entry.file_menu);
        REQUIRE(edit_menu == entry.edit_menu);
        REQUIRE(view_menu == entry.view_menu);
        REQUIRE(settings_menu == entry.settings_menu);
        REQUIRE(plugins_menu == entry.plugins_menu);
        REQUIRE(development_menu == entry.development_menu);
        REQUIRE(tests_menu == entry.tests_menu);
        REQUIRE(interface_language_menu == entry.interface_language_menu);
        REQUIRE(category_language_menu == entry.category_language_menu);
    }
}

TEST_CASE("Settings menu actions are translated for all supported UI languages")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt_context;

    struct ExpectedTranslation {
        Language language;
        QString system_compatibility_check;
        QString select_llm;
        QString manage_category_whitelists;
        QString interface_language;
        QString category_language;
        QString reset_learned_behavior;
        QString clear_cache;
    };

    const std::vector<ExpectedTranslation> expected = {
        {Language::English,
         QStringLiteral("System compatibility check…"),
         QStringLiteral("Select &LLM…"),
         QStringLiteral("Manage category whitelists…"),
         QStringLiteral("Interface &language"),
         QStringLiteral("Category &language"),
         QStringLiteral("Reset learned behavior…"),
         QStringLiteral("Clear cache…")},
        {Language::French,
         QStringLiteral("Vérification de la compatibilité du système…"),
         QStringLiteral("Sélectionner le &LLM…"),
         QStringLiteral("Gérer les listes blanches de catégories…"),
         QStringLiteral("Langue de l'&interface"),
         QStringLiteral("Langue des &catégories"),
         QStringLiteral("Réinitialiser le comportement appris…"),
         QStringLiteral("Vider le cache…")},
        {Language::German,
         QStringLiteral("Systemkompatibilitätsprüfung…"),
         QStringLiteral("&LLM auswählen…"),
         QStringLiteral("Kategorie-Whitelists verwalten…"),
         QStringLiteral("&Sprache der Benutzeroberfläche"),
         QStringLiteral("&Kategoriesprache"),
         QStringLiteral("Gelerntes Verhalten zurücksetzen…"),
         QStringLiteral("Cache leeren…")},
        {Language::Hindi,
         QStringLiteral("सिस्टम संगतता जाँच…"),
         QStringLiteral("&LLM चुनें…"),
         QStringLiteral("श्रेणी श्वेतसूचियाँ प्रबंधित करें…"),
         QStringLiteral("इंटरफ़ेस &भाषा"),
         QStringLiteral("श्रेणी &भाषा"),
         QStringLiteral("सीखे गए व्यवहार को रीसेट करें…"),
         QStringLiteral("कैश साफ़ करें…")},
        {Language::Italian,
         QStringLiteral("Verifica compatibilità del sistema…"),
         QStringLiteral("Seleziona &LLM…"),
         QStringLiteral("Gestisci whitelist delle categorie…"),
         QStringLiteral("Lingua dell'&interfaccia"),
         QStringLiteral("Lingua delle &categorie"),
         QStringLiteral("Reimposta il comportamento appreso…"),
         QStringLiteral("Svuota cache…")},
        {Language::Swedish,
         QStringLiteral("Systemkompatibilitetskontroll…"),
         QStringLiteral("&Välj LLM…"),
         QStringLiteral("Hantera kategorivitlistor…"),
         QStringLiteral("&Gränssnittsspråk"),
         QStringLiteral("&Kategorispråk"),
         QStringLiteral("Återställ inlärt beteende…"),
         QStringLiteral("Rensa cacheminne…")},
        {Language::Icelandic,
         QStringLiteral("Athugun á samhæfni kerfis…"),
         QStringLiteral("&Veldu LLM…"),
         QStringLiteral("Stjórna undanþágulistum fyrir flokka…"),
         QStringLiteral("&Tungumál viðmóts"),
         QStringLiteral("&Tungumál flokka"),
         QStringLiteral("Endurstilla lærða hegðun…"),
         QStringLiteral("Hreinsa skyndiminni…")},
        {Language::Norwegian,
         QStringLiteral("Kontroll av systemkompatibilitet…"),
         QStringLiteral("&Velg LLM…"),
         QStringLiteral("Administrer kategorihvitelister …"),
         QStringLiteral("&Grensesnittspråk"),
         QStringLiteral("&Kategorispråk"),
         QStringLiteral("Tilbakestill lært atferd…"),
         QStringLiteral("Tøm bufferen …")},
        {Language::Finnish,
         QStringLiteral("Järjestelmän yhteensopivuuden tarkistus…"),
         QStringLiteral("&Valitse LLM…"),
         QStringLiteral("Hallinnoi sallittujen luokkien luetteloita…"),
         QStringLiteral("&Käyttöliittymän kieli"),
         QStringLiteral("&Luokan kieli"),
         QStringLiteral("Nollaa opittu käyttäytyminen…"),
         QStringLiteral("Tyhjennä välimuisti…")},
        {Language::Danish,
         QStringLiteral("Kontrol af systemkompatibilitet…"),
         QStringLiteral("&Vælg LLM…"),
         QStringLiteral("Administrer kategorihvidlister…"),
         QStringLiteral("&Interface sprog"),
         QStringLiteral("&Kategori sprog"),
         QStringLiteral("Nulstil indlært adfærd…"),
         QStringLiteral("Ryd cache…")},
        {Language::Spanish,
         QStringLiteral("Comprobación de compatibilidad del sistema…"),
         QStringLiteral("Seleccionar &LLM…"),
         QStringLiteral("Gestionar listas blancas de categorías…"),
         QStringLiteral("Idioma de la &interfaz"),
         QStringLiteral("Idioma de la &categoría"),
         QStringLiteral("Restablecer el comportamiento aprendido…"),
         QStringLiteral("Borrar caché…")},
        {Language::Dutch,
         QStringLiteral("Systeemcompatibiliteitscontrole…"),
         QStringLiteral("Selecteer &LLM…"),
         QStringLiteral("Categoriewhitelists beheren…"),
         QStringLiteral("&Interfacetaal"),
         QStringLiteral("&Categorietaal"),
         QStringLiteral("Aangeleerd gedrag resetten…"),
         QStringLiteral("Cache wissen…")},
        {Language::Turkish,
         QStringLiteral("Sistem uyumluluk denetimi…"),
         QStringLiteral("&LLM seç…"),
         QStringLiteral("Kategori beyaz listelerini yönet…"),
         QStringLiteral("Arayüz &dili"),
         QStringLiteral("Kategori &dili"),
         QStringLiteral("Öğrenilen davranışı sıfırla…"),
         QStringLiteral("Önbelleği temizle…")},
        {Language::Korean,
         QStringLiteral("시스템 호환성 검사…"),
         QStringLiteral("&LLM 선택…"),
         QStringLiteral("카테고리 화이트리스트 관리…"),
         QStringLiteral("인터페이스 &언어"),
         QStringLiteral("분류 &언어"),
         QStringLiteral("학습된 동작 재설정…"),
         QStringLiteral("캐시 비우기…")},
        {Language::SimplifiedChinese,
         QStringLiteral("系统兼容性检查…"),
         QStringLiteral("&选择LLM…"),
         QStringLiteral("管理类别白名单…"),
         QStringLiteral("&界面语言"),
         QStringLiteral("&类别语言"),
         QStringLiteral("重置已学习的行为…"),
         QStringLiteral("清除缓存…")}
    };

    for (const auto& entry : expected) {
        TranslationManager::instance().set_language(entry.language);

        const auto system_compatibility_check =
            QCoreApplication::translate("UiTranslator", "System compatibility check…");
        const auto select_llm = QCoreApplication::translate("UiTranslator", "Select &LLM…");
        const auto manage_category_whitelists =
            QCoreApplication::translate("UiTranslator", "Manage category whitelists…");
        const auto interface_language =
            QCoreApplication::translate("UiTranslator", "Interface &language");
        const auto category_language =
            QCoreApplication::translate("UiTranslator", "Category &language");
        const auto reset_learned_behavior =
            QCoreApplication::translate("UiTranslator", "Reset learned behavior…");
        const auto clear_cache =
            QCoreApplication::translate("UiTranslator", "Clear cache…");

        CAPTURE(static_cast<int>(entry.language),
                system_compatibility_check,
                select_llm,
                manage_category_whitelists,
                interface_language,
                category_language,
                reset_learned_behavior,
                clear_cache);

        REQUIRE(system_compatibility_check == entry.system_compatibility_check);
        REQUIRE(select_llm == entry.select_llm);
        REQUIRE(manage_category_whitelists == entry.manage_category_whitelists);
        REQUIRE(interface_language == entry.interface_language);
        REQUIRE(category_language == entry.category_language);
        REQUIRE(reset_learned_behavior == entry.reset_learned_behavior);
        REQUIRE(clear_cache == entry.clear_cache);
    }
}

TEST_CASE("Updater strings are translated for all supported UI languages") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt_context;

    struct ExpectedTranslation {
        Language language;
        QString update_failed;
        QString update_manually;
        QString prepare_failed;
        QString installer_launch_failed;
        QString no_download_target;
        QString downloading_update;
        QString downloading_installer;
        QString installer_ready;
        QString quit_and_launch_message;
        QString quit_and_launch_button;
        QString whats_new_in_version;
    };

    const std::vector<ExpectedTranslation> expected = {
        {Language::English,
         QStringLiteral("Update Failed"),
         QStringLiteral("Update manually"),
         QStringLiteral("Failed to prepare the update installer.\n%1"),
         QStringLiteral("The installer could not be launched."),
         QStringLiteral("No download target is available for this update."),
         QStringLiteral("Downloading Update"),
         QStringLiteral("Downloading the update installer..."),
         QStringLiteral("Installer Ready"),
         QStringLiteral("Quit the app and launch the installer to update"),
         QStringLiteral("Quit and Launch Installer"),
         QStringLiteral("What's new in version %1:")},
        {Language::French,
         QStringLiteral("Échec de la mise à jour"),
         QStringLiteral("Mettre à jour manuellement"),
         QStringLiteral("Échec de la préparation du programme d'installation de la mise à jour.\n%1"),
         QStringLiteral("Le programme d'installation n'a pas pu être lancé."),
         QStringLiteral("Aucune cible de téléchargement n'est disponible pour cette mise à jour."),
         QStringLiteral("Téléchargement de la mise à jour"),
         QStringLiteral("Téléchargement du programme d'installation de la mise à jour..."),
         QStringLiteral("Programme d'installation prêt"),
         QStringLiteral("Quittez l'application et lancez le programme d'installation pour effectuer la mise à jour"),
         QStringLiteral("Quitter et lancer le programme d'installation"),
         QStringLiteral("Nouveautés de la version %1 :")},
        {Language::German,
         QStringLiteral("Update fehlgeschlagen"),
         QStringLiteral("Manuell aktualisieren"),
         QStringLiteral("Das Update-Installationsprogramm konnte nicht vorbereitet werden.\n%1"),
         QStringLiteral("Das Installationsprogramm konnte nicht gestartet werden."),
         QStringLiteral("Für dieses Update ist kein Download-Ziel verfügbar."),
         QStringLiteral("Update wird heruntergeladen"),
         QStringLiteral("Das Update-Installationsprogramm wird heruntergeladen..."),
         QStringLiteral("Installationsprogramm bereit"),
         QStringLiteral("Beenden Sie die App und starten Sie das Installationsprogramm, um zu aktualisieren"),
         QStringLiteral("Beenden und Installationsprogramm starten"),
         QStringLiteral("Neuerungen in Version %1:")},
        {Language::Hindi,
         QStringLiteral("अपडेट विफल"),
         QStringLiteral("मैन्युअल रूप से अपडेट करें"),
         QStringLiteral("अपडेट इंस्टॉलर तैयार नहीं किया जा सका।\n%1"),
         QStringLiteral("इंस्टॉलर शुरू नहीं किया जा सका।"),
         QStringLiteral("इस अपडेट के लिए कोई डाउनलोड लक्ष्य उपलब्ध नहीं है।"),
         QStringLiteral("अपडेट डाउनलोड हो रहा है"),
         QStringLiteral("अपडेट इंस्टॉलर डाउनलोड किया जा रहा है..."),
         QStringLiteral("इंस्टॉलर तैयार है"),
         QStringLiteral("अपडेट करने के लिए ऐप बंद करें और इंस्टॉलर चलाएँ"),
         QStringLiteral("बंद करें और इंस्टॉलर चलाएँ"),
         QStringLiteral("संस्करण %1 में नया क्या है:")},
        {Language::Italian,
         QStringLiteral("Aggiornamento non riuscito"),
         QStringLiteral("Aggiorna manualmente"),
         QStringLiteral("Impossibile preparare il programma di installazione dell'aggiornamento.\n%1"),
         QStringLiteral("Impossibile avviare il programma di installazione."),
         QStringLiteral("Nessuna destinazione di download disponibile per questo aggiornamento."),
         QStringLiteral("Download aggiornamento"),
         QStringLiteral("Download del programma di installazione dell'aggiornamento..."),
         QStringLiteral("Programma di installazione pronto"),
         QStringLiteral("Chiudi l'app e avvia il programma di installazione per aggiornare"),
         QStringLiteral("Chiudi e avvia il programma di installazione"),
         QStringLiteral("Novità della versione %1:")},
        {Language::Swedish,
         QStringLiteral("Uppdateringen misslyckades"),
         QStringLiteral("Uppdatera manuellt"),
         QStringLiteral("Det gick inte att förbereda installationsprogrammet för uppdateringen.\n%1"),
         QStringLiteral("Installationsprogrammet kunde inte startas."),
         QStringLiteral("Inget nedladdningsmål är tillgängligt för den här uppdateringen."),
         QStringLiteral("Laddar ner uppdatering"),
         QStringLiteral("Laddar ner installationsprogrammet för uppdateringen..."),
         QStringLiteral("Installatör redo"),
         QStringLiteral("Avsluta appen och starta installationsprogrammet för att uppdatera"),
         QStringLiteral("Avsluta och starta installationsprogrammet"),
         QStringLiteral("Vad är nytt i version %1:")},
        {Language::Icelandic,
         QStringLiteral("Uppfærsla mistókst"),
         QStringLiteral("Uppfærðu handvirkt"),
         QStringLiteral("Mistókst að undirbúa uppsetningarforritið.\n%1"),
         QStringLiteral("Ekki var hægt að ræsa uppsetningarforritið."),
         QStringLiteral("Ekkert niðurhalsmarkmið er í boði fyrir þessa uppfærslu."),
         QStringLiteral("Að sækja uppfærslu"),
         QStringLiteral("Hleður niður uppsetningarforritinu..."),
         QStringLiteral("Uppsetningarforrit tilbúið"),
         QStringLiteral("Slepptu forritinu og ræstu uppsetningarforritið til að uppfæra"),
         QStringLiteral("Hætta og ræstu uppsetningarforritið"),
         QStringLiteral("Hvað er nýtt í útgáfu %1:")},
        {Language::Norwegian,
         QStringLiteral("Oppdatering mislyktes"),
         QStringLiteral("Oppdater manuelt"),
         QStringLiteral("Kunne ikke klargjøre installasjonsprogrammet for oppdateringen.\n%1"),
         QStringLiteral("Installasjonsprogrammet kunne ikke startes."),
         QStringLiteral("Ingen nedlastingsmål er tilgjengelig for denne oppdateringen."),
         QStringLiteral("Laster ned oppdatering"),
         QStringLiteral("Laster ned oppdateringsinstallasjonsprogrammet..."),
         QStringLiteral("Installatør klar"),
         QStringLiteral("Avslutt appen og start installasjonsprogrammet for å oppdatere"),
         QStringLiteral("Avslutt og start installasjonsprogrammet"),
         QStringLiteral("Hva er nytt i versjon %1:")},
        {Language::Finnish,
         QStringLiteral("Päivitys epäonnistui"),
         QStringLiteral("Päivitä manuaalisesti"),
         QStringLiteral("Päivityksen asennusohjelman valmistelu epäonnistui.\n%1"),
         QStringLiteral("Asennusohjelmaa ei voitu käynnistää."),
         QStringLiteral("Tälle päivitykselle ei ole saatavilla latauskohdetta."),
         QStringLiteral("Ladataan päivitystä"),
         QStringLiteral("Ladataan päivityksen asennusohjelmaa..."),
         QStringLiteral("Asennusvalmis"),
         QStringLiteral("Lopeta sovellus ja käynnistä asennusohjelma päivittääksesi"),
         QStringLiteral("Lopeta ja käynnistä asennusohjelma"),
         QStringLiteral("Mitä uutta versiossa %1:")},
        {Language::Danish,
         QStringLiteral("Opdatering mislykkedes"),
         QStringLiteral("Opdater manuelt"),
         QStringLiteral("Kunne ikke forberede opdateringsinstallationsprogrammet.\n%1"),
         QStringLiteral("Installationsprogrammet kunne ikke startes."),
         QStringLiteral("Intet downloadmål er tilgængeligt for denne opdatering."),
         QStringLiteral("Downloader opdatering"),
         QStringLiteral("Downloader opdateringsinstallationsprogrammet..."),
         QStringLiteral("Installatør klar"),
         QStringLiteral("Afslut appen og start installationsprogrammet for at opdatere"),
         QStringLiteral("Afslut og start installationsprogrammet"),
         QStringLiteral("Hvad er nyt i version %1:")},
        {Language::Spanish,
         QStringLiteral("La actualización falló"),
         QStringLiteral("Actualizar manualmente"),
         QStringLiteral("No se pudo preparar el instalador de la actualización.\n%1"),
         QStringLiteral("No se pudo ejecutar el instalador."),
         QStringLiteral("No hay un destino de descarga disponible para esta actualización."),
         QStringLiteral("Descargando actualización"),
         QStringLiteral("Descargando el instalador de la actualización..."),
         QStringLiteral("Instalador listo"),
         QStringLiteral("Cierra la aplicación y ejecuta el instalador para actualizar"),
         QStringLiteral("Cerrar y ejecutar instalador"),
         QStringLiteral("Novedades de la versión %1:")},
        {Language::Dutch,
         QStringLiteral("Bijwerken mislukt"),
         QStringLiteral("Handmatig bijwerken"),
         QStringLiteral("Het installatieprogramma van de update kon niet worden voorbereid.\n%1"),
         QStringLiteral("Het installatieprogramma kon niet worden gestart."),
         QStringLiteral("Er is geen downloaddoel beschikbaar voor deze update."),
         QStringLiteral("Update downloaden"),
         QStringLiteral("Het installatieprogramma van de update wordt gedownload..."),
         QStringLiteral("Installatieprogramma gereed"),
         QStringLiteral("Sluit de app af en start het installatieprogramma om bij te werken"),
         QStringLiteral("Afsluiten en installatieprogramma starten"),
         QStringLiteral("Nieuw in versie %1:")},
        {Language::Turkish,
         QStringLiteral("Güncelleme başarısız oldu"),
         QStringLiteral("Elle güncelle"),
         QStringLiteral("Güncelleme yükleyicisi hazırlanamadı.\n%1"),
         QStringLiteral("Yükleyici başlatılamadı."),
         QStringLiteral("Bu güncelleme için kullanılabilir bir indirme hedefi yok."),
         QStringLiteral("Güncelleme indiriliyor"),
         QStringLiteral("Güncelleme yükleyicisi indiriliyor..."),
         QStringLiteral("Yükleyici hazır"),
         QStringLiteral("Güncellemek için uygulamadan çıkın ve yükleyiciyi başlatın"),
         QStringLiteral("Çık ve yükleyiciyi başlat"),
         QStringLiteral("%1 sürümündeki yenilikler:")},
        {Language::Korean,
         QStringLiteral("업데이트 실패"),
         QStringLiteral("수동으로 업데이트"),
         QStringLiteral("업데이트 설치 프로그램을 준비하지 못했습니다.\n%1"),
         QStringLiteral("설치 프로그램을 실행할 수 없습니다."),
         QStringLiteral("이 업데이트에 사용할 다운로드 대상이 없습니다."),
         QStringLiteral("업데이트 다운로드 중"),
         QStringLiteral("업데이트 설치 프로그램을 다운로드하는 중..."),
         QStringLiteral("설치 프로그램 준비 완료"),
         QStringLiteral("업데이트하려면 앱을 종료하고 설치 프로그램을 실행하세요"),
         QStringLiteral("종료 후 설치 프로그램 실행"),
         QStringLiteral("%1 버전의 새로운 기능:")},
        {Language::SimplifiedChinese,
         QStringLiteral("更新失败"),
         QStringLiteral("手动更新"),
         QStringLiteral("无法准备更新安装程序。\n%1"),
         QStringLiteral("安装程序无法启动。"),
         QStringLiteral("此更新没有可用的下载目标。"),
         QStringLiteral("下载更新"),
         QStringLiteral("正在下载更新安装程序..."),
         QStringLiteral("安装程序已就绪"),
         QStringLiteral("退出应用程序并启动安装程序进行更新"),
         QStringLiteral("退出并启动安装程序"),
         QStringLiteral("版本 %1 中的新增内容：")}
    };

    for (const auto& entry : expected) {
        TranslationManager::instance().set_language(entry.language);

        const auto update_failed = QCoreApplication::translate("QObject", "Update Failed");
        const auto update_manually = QCoreApplication::translate("QObject", "Update manually");
        const auto prepare_failed = QCoreApplication::translate("QObject", "Failed to prepare the update installer.\n%1");
        const auto installer_launch_failed = QCoreApplication::translate("QObject", "The installer could not be launched.");
        const auto no_download_target = QCoreApplication::translate("QObject", "No download target is available for this update.");
        const auto downloading_update = QCoreApplication::translate("QObject", "Downloading Update");
        const auto downloading_installer = QCoreApplication::translate("QObject", "Downloading the update installer...");
        const auto installer_ready = QCoreApplication::translate("QObject", "Installer Ready");
        const auto quit_and_launch_message = QCoreApplication::translate("QObject", "Quit the app and launch the installer to update");
        const auto quit_and_launch_button = QCoreApplication::translate("QObject", "Quit and Launch Installer");
        const auto whats_new_in_version = QCoreApplication::translate("QObject", "What's new in version %1:");

        CAPTURE(static_cast<int>(entry.language),
                update_failed,
                update_manually,
                prepare_failed,
                installer_launch_failed,
                no_download_target,
                downloading_update,
                downloading_installer,
                installer_ready,
                quit_and_launch_message,
                quit_and_launch_button,
                whats_new_in_version);

        REQUIRE(update_failed == entry.update_failed);
        REQUIRE(update_manually == entry.update_manually);
        REQUIRE(prepare_failed == entry.prepare_failed);
        REQUIRE(installer_launch_failed == entry.installer_launch_failed);
        REQUIRE(no_download_target == entry.no_download_target);
        REQUIRE(downloading_update == entry.downloading_update);
        REQUIRE(downloading_installer == entry.downloading_installer);
        REQUIRE(installer_ready == entry.installer_ready);
        REQUIRE(quit_and_launch_message == entry.quit_and_launch_message);
        REQUIRE(quit_and_launch_button == entry.quit_and_launch_button);
        REQUIRE(whats_new_in_version == entry.whats_new_in_version);
    }
}

TEST_CASE("Quick Start guide content follows the selected app language", "[help]")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt_context;

    TranslationManager::instance().set_language(Language::English);
    const QString english = MainAppHelpActions::quick_start_markdown_for_language(
        TranslationManager::instance().current_language());
    REQUIRE(english.contains(QStringLiteral("# Quick Start Guide")));
    REQUIRE(english.contains(QStringLiteral("Safe First Run")));
    REQUIRE(english.contains(QStringLiteral("small test folder")));
    REQUIRE(english.contains(QStringLiteral("Choose a Folder")));
    REQUIRE(english.contains(QStringLiteral("auto-approval")));
#ifdef _WIN32
    REQUIRE(english.contains(QStringLiteral("Windows Notes")));
    REQUIRE(english.contains(QStringLiteral("Windows Explorer Extension")));
#else
    REQUIRE_FALSE(english.contains(QStringLiteral("Windows Explorer Extension")));
#endif

    TranslationManager::instance().set_language(Language::French);
    const QString french = MainAppHelpActions::quick_start_markdown_for_language(
        TranslationManager::instance().current_language());
    REQUIRE(french.contains(QStringLiteral("# Guide de demarrage rapide")));
    REQUIRE(french.contains(QStringLiteral("Choisir un dossier")));
#ifdef _WIN32
    REQUIRE(french.contains(QStringLiteral("# Notes Windows")));
    REQUIRE_FALSE(french.contains(QStringLiteral("# Windows Notes")));
#endif

    TranslationManager::instance().set_language(Language::Korean);
    const QString korean = MainAppHelpActions::quick_start_markdown_for_language(
        TranslationManager::instance().current_language());
    REQUIRE(korean.contains(QStringLiteral("# 빠른 시작 가이드")));
    REQUIRE(korean.contains(QStringLiteral("폴더 선택")));
#ifdef _WIN32
    REQUIRE(korean.contains(QStringLiteral("# Windows 참고 사항")));
#endif

    TranslationManager::instance().set_language(Language::Hindi);
    const QString hindi = MainAppHelpActions::quick_start_markdown_for_language(
        TranslationManager::instance().current_language());
    REQUIRE(hindi.contains(QStringLiteral("# त्वरित प्रारंभ मार्गदर्शिका")));
    REQUIRE(hindi.contains(QStringLiteral("फ़ोल्डर चुनें")));

    TranslationManager::instance().set_language(Language::Swedish);
    const QString swedish = MainAppHelpActions::quick_start_markdown_for_language(
        TranslationManager::instance().current_language());
    REQUIRE(swedish.contains(QStringLiteral("# Snabbstartguide")));
    REQUIRE(swedish.contains(QStringLiteral("Valj en mapp")));

    TranslationManager::instance().set_language(Language::Icelandic);
    const QString icelandic = MainAppHelpActions::quick_start_markdown_for_language(
        TranslationManager::instance().current_language());
    REQUIRE(icelandic.contains(QStringLiteral("# Flytileidarvisir")));
    REQUIRE(icelandic.contains(QStringLiteral("Veldu moppu")));

    TranslationManager::instance().set_language(Language::Norwegian);
    const QString norwegian = MainAppHelpActions::quick_start_markdown_for_language(
        TranslationManager::instance().current_language());
    REQUIRE(norwegian.contains(QStringLiteral("# Hurtigstartguide")));
    REQUIRE(norwegian.contains(QStringLiteral("Velg en mappe")));

    TranslationManager::instance().set_language(Language::Finnish);
    const QString finnish = MainAppHelpActions::quick_start_markdown_for_language(
        TranslationManager::instance().current_language());
    REQUIRE(finnish.contains(QStringLiteral("# Pika-aloitusopas")));
    REQUIRE(finnish.contains(QStringLiteral("Valitse kansio")));

    TranslationManager::instance().set_language(Language::Danish);
    const QString danish = MainAppHelpActions::quick_start_markdown_for_language(
        TranslationManager::instance().current_language());
    REQUIRE(danish.contains(QStringLiteral("# Hurtig startvejledning")));
    REQUIRE(danish.contains(QStringLiteral("Vaelg en mappe")));

    TranslationManager::instance().set_language(Language::SimplifiedChinese);
    const QString simplified_chinese = MainAppHelpActions::quick_start_markdown_for_language(
        TranslationManager::instance().current_language());
    REQUIRE(simplified_chinese.contains(QStringLiteral("# 快速入门指南")));
    REQUIRE(simplified_chinese.contains(QStringLiteral("选择一个文件夹")));
#ifdef _WIN32
    REQUIRE(simplified_chinese.contains(QStringLiteral("# Windows 说明")));
#endif
}

TEST_CASE("What's New content is packaged for the current app version", "[release-notes]")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt_context;

    const QString version = QString::fromStdString(APP_VERSION.to_numeric_string());
    const QString markdown = WhatsNewContent::markdown_for_version(version);

    REQUIRE(markdown.startsWith(QStringLiteral("## Highlights\n\n- Get started with the smaller **Light** edition")));
    REQUIRE(markdown.contains(QStringLiteral("locally synced Dropbox folders")));
    REQUIRE(markdown.contains(QStringLiteral("without periodic online license checks")));
    REQUIRE(markdown.contains(QStringLiteral("non-English filenames on Windows")));

    const QString v2_0_version = QStringLiteral("2.0.0");
    const QString v2_0_notes = WhatsNewContent::markdown_for_version(v2_0_version);
    REQUIRE(v2_0_notes.startsWith(QStringLiteral("## Highlights\n\n- Sort into an existing folder structure")));
    REQUIRE(v2_0_notes.section(QStringLiteral("\n- "), 2, 2).startsWith(QStringLiteral("Refined folder routing")));
    REQUIRE(v2_0_notes.contains(QStringLiteral("filename word limits")));
    REQUIRE(v2_0_notes.contains(QStringLiteral("Metal backend detection")));
    REQUIRE(v2_0_notes.contains(QStringLiteral("image-analysis benchmark")));

    for (const auto& locale : kInterfaceLanguages) {
        CAPTURE(locale.code);
        const QString notes = WhatsNewContent::markdown_for_version(version, locale.id);
        CHECK(WhatsNewContent::markdown_for_version(QStringLiteral("2.1.1"), locale.id) ==
              WhatsNewContent::markdown_for_version(QStringLiteral("2.1.0"), locale.id));
        CHECK(WhatsNewContent::markdown_for_version(QStringLiteral("2.1.2"), locale.id) ==
              WhatsNewContent::markdown_for_version(QStringLiteral("2.1.0"), locale.id));
        REQUIRE(notes.contains(QStringLiteral("**Light**")));
        REQUIRE(notes.contains(QStringLiteral("**Cloud Folder Tools**")));
        REQUIRE(notes.contains(QStringLiteral("Dropbox")));
        REQUIRE(notes.contains(QStringLiteral("OneDrive")));
        REQUIRE_FALSE(notes.contains(QStringLiteral("Johnny.Decimal Support")));
        REQUIRE(notes.count(QStringLiteral("\n- ")) == 5);
        const QString localized_v2_0 = WhatsNewContent::markdown_for_version(v2_0_version, locale.id);
        REQUIRE(localized_v2_0.section(QStringLiteral("\n- "), 3, 3).contains(QStringLiteral("Qwen3.5 4B")));
        if (locale.id != Language::English) {
            REQUIRE(notes != markdown);
            REQUIRE(localized_v2_0 != v2_0_notes);
        } else {
            REQUIRE(notes == markdown);
        }
    }

    const QString previous_release = WhatsNewContent::markdown_for_version(QStringLiteral("1.9.2"));
    REQUIRE(previous_release.contains(QStringLiteral("Fixed a Windows issue")));
    REQUIRE(previous_release.contains(QStringLiteral("close before sorting started")));

    const QString localized_version = QStringLiteral("1.9.1");
    const QString localized_english = WhatsNewContent::markdown_for_version(localized_version);
    REQUIRE(localized_english.contains(QStringLiteral("SSE4.2-capable x64 CPUs")));
    REQUIRE(localized_english.contains(QStringLiteral("CA bundle staging")));

    const QString french = WhatsNewContent::markdown_for_version(localized_version, Language::French);
    REQUIRE(french.contains(QStringLiteral("Points forts")));
    REQUIRE_FALSE(french.contains(QStringLiteral("Highlights")));

    const std::vector<Language> localized_languages = {
        Language::French,
        Language::German,
        Language::Hindi,
        Language::Italian,
        Language::Spanish,
        Language::Turkish,
        Language::Korean,
        Language::SimplifiedChinese,
        Language::Dutch,
        Language::Swedish,
        Language::Icelandic,
        Language::Norwegian,
        Language::Finnish,
        Language::Danish,
        Language::Portuguese,
        Language::Polish,
        Language::Russian,
        Language::Ukrainian,
    };

    for (const Language language : localized_languages) {
        INFO("Language enum value: " << static_cast<int>(language));
        for (const QString& release : {version, QStringLiteral("1.9.2"), localized_version}) {
            CAPTURE(release);
            const QString localized = WhatsNewContent::markdown_for_version(release, language);
            REQUIRE_FALSE(localized.isEmpty());
            REQUIRE(localized != WhatsNewContent::markdown_for_version(release, Language::English));
        }
    }

    REQUIRE(WhatsNewContent::markdown_for_version(QStringLiteral("bad/version")).isEmpty());
    REQUIRE(WhatsNewContent::markdown_for_version(QStringLiteral("bad/version"), Language::French)
                .isEmpty());
}

TEST_CASE("Interface language action labels are translated for the newly added Nordic UI languages")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt_context;

    struct ExpectedTranslation {
        Language language;
        QString swedish;
        QString icelandic;
        QString norwegian;
        QString finnish;
        QString danish;
    };

    const std::vector<ExpectedTranslation> expected = {
        {Language::English,
         QStringLiteral("&Swedish"),
         QStringLiteral("&Icelandic"),
         QStringLiteral("&Norwegian"),
         QStringLiteral("&Finnish"),
         QStringLiteral("&Danish")},
        {Language::French,
         QStringLiteral("&Suédois"),
         QStringLiteral("&Islandais"),
         QStringLiteral("&Norvégien"),
         QStringLiteral("&Finlandais"),
         QStringLiteral("&Danois")},
        {Language::German,
         QStringLiteral("&Schwedisch"),
         QStringLiteral("&Isländisch"),
         QStringLiteral("&Norwegisch"),
         QStringLiteral("&Finnisch"),
         QStringLiteral("&Dänisch")},
        {Language::Hindi,
         QStringLiteral("&स्वीडिश"),
         QStringLiteral("&आइसलैंड का"),
         QStringLiteral("&नार्वेजियन"),
         QStringLiteral("&फिनिश"),
         QStringLiteral("&डेनिश")},
        {Language::Italian,
         QStringLiteral("&Svedese"),
         QStringLiteral("&Islandese"),
         QStringLiteral("&Norvegese"),
         QStringLiteral("&Finlandese"),
         QStringLiteral("&Danese")},
        {Language::Swedish,
         QStringLiteral("&svenska"),
         QStringLiteral("&isländska"),
         QStringLiteral("&norska"),
         QStringLiteral("&finska"),
         QStringLiteral("&danska")},
        {Language::Icelandic,
         QStringLiteral("&sænsku"),
         QStringLiteral("&íslenskur"),
         QStringLiteral("&norska"),
         QStringLiteral("&finnska"),
         QStringLiteral("&danska")},
        {Language::Norwegian,
         QStringLiteral("&svensk"),
         QStringLiteral("&islandsk"),
         QStringLiteral("&norsk"),
         QStringLiteral("&finsk"),
         QStringLiteral("&dansk")},
        {Language::Finnish,
         QStringLiteral("&ruotsinkielinen"),
         QStringLiteral("&islantilainen"),
         QStringLiteral("&norjalainen"),
         QStringLiteral("&suomalainen"),
         QStringLiteral("&tanskalainen")},
        {Language::Danish,
         QStringLiteral("&svensk"),
         QStringLiteral("&islandsk"),
         QStringLiteral("&norsk"),
         QStringLiteral("&finsk"),
         QStringLiteral("&dansk")},
        {Language::Spanish,
         QStringLiteral("&Sueco"),
         QStringLiteral("&Islandés"),
         QStringLiteral("&Noruego"),
         QStringLiteral("&Finlandés"),
         QStringLiteral("&Danés")},
        {Language::Dutch,
         QStringLiteral("&Zweeds"),
         QStringLiteral("&IJslands"),
         QStringLiteral("&Noors"),
         QStringLiteral("&Fins"),
         QStringLiteral("&Deens")},
        {Language::Turkish,
         QStringLiteral("&İsveççe"),
         QStringLiteral("&İzlandaca"),
         QStringLiteral("&Norveççe"),
         QStringLiteral("&Fince"),
         QStringLiteral("&Danimarka")},
        {Language::Korean,
         QStringLiteral("&스웨덴어"),
         QStringLiteral("&아이슬란드어"),
         QStringLiteral("&노르웨이 인"),
         QStringLiteral("&핀란드어"),
         QStringLiteral("&덴마크 말")},
        {Language::SimplifiedChinese,
         QStringLiteral("&瑞典"),
         QStringLiteral("&冰岛语"),
         QStringLiteral("&挪威"),
         QStringLiteral("&芬兰"),
         QStringLiteral("&丹麦语")}
    };

    for (const auto& entry : expected) {
        TranslationManager::instance().set_language(entry.language);

        const auto swedish = QCoreApplication::translate("UiTranslator", "&Swedish");
        const auto icelandic = QCoreApplication::translate("UiTranslator", "&Icelandic");
        const auto norwegian = QCoreApplication::translate("UiTranslator", "&Norwegian");
        const auto finnish = QCoreApplication::translate("UiTranslator", "&Finnish");
        const auto danish = QCoreApplication::translate("UiTranslator", "&Danish");

        CAPTURE(static_cast<int>(entry.language), swedish, icelandic, norwegian, finnish, danish);

        REQUIRE(swedish == entry.swedish);
        REQUIRE(icelandic == entry.icelandic);
        REQUIRE(norwegian == entry.norwegian);
        REQUIRE(finnish == entry.finnish);
        REQUIRE(danish == entry.danish);
    }
}

TEST_CASE("Simplified Chinese interface language action label is translated for all supported UI languages")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt_context;

    struct ExpectedTranslation {
        Language language;
        QString simplified_chinese;
    };

    const std::vector<ExpectedTranslation> expected = {
        {Language::English, QStringLiteral("&Simplified Chinese")},
        {Language::French, QStringLiteral("&Chinois simplifié")},
        {Language::German, QStringLiteral("&Vereinfachtes Chinesisch")},
        {Language::Hindi, QStringLiteral("&सरलीकृत चीनी")},
        {Language::Italian, QStringLiteral("&Cinese semplificato")},
        {Language::Swedish, QStringLiteral("&förenklad kinesiska")},
        {Language::Icelandic, QStringLiteral("&einfölduð kínverska")},
        {Language::Norwegian, QStringLiteral("&forenklet kinesisk")},
        {Language::Finnish, QStringLiteral("&yksinkertaistettu kiina")},
        {Language::Danish, QStringLiteral("&forenklet kinesisk")},
        {Language::Spanish, QStringLiteral("&Chino simplificado")},
        {Language::Dutch, QStringLiteral("&Vereenvoudigd Chinees")},
        {Language::Turkish, QStringLiteral("&Basitleştirilmiş Çince")},
        {Language::Korean, QStringLiteral("&중국어 간체")},
        {Language::SimplifiedChinese, QStringLiteral("&简体中文")}
    };

    for (const auto& entry : expected) {
        TranslationManager::instance().set_language(entry.language);

        const auto simplified_chinese =
            QCoreApplication::translate("UiTranslator", "&Simplified Chinese");

        CAPTURE(static_cast<int>(entry.language), simplified_chinese);
        REQUIRE(simplified_chinese == entry.simplified_chinese);
    }
}

TEST_CASE("Interface language labels keep localized capitalization style")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt_context;

    struct ExpectedTranslation {
        Language language;
        const char* source;
        QString translation;
    };

    const std::vector<ExpectedTranslation> expected = {
        {Language::French, "&Swedish", QStringLiteral("&Suédois")},
        {Language::French, "&Icelandic", QStringLiteral("&Islandais")},
        {Language::French, "&Norwegian", QStringLiteral("&Norvégien")},
        {Language::French, "&Finnish", QStringLiteral("&Finlandais")},
        {Language::French, "&Danish", QStringLiteral("&Danois")},
        {Language::German, "&Icelandic", QStringLiteral("&Isländisch")},
        {Language::German, "&Norwegian", QStringLiteral("&Norwegisch")},
        {Language::German, "&Finnish", QStringLiteral("&Finnisch")},
        {Language::German, "&Danish", QStringLiteral("&Dänisch")},
        {Language::Spanish, "&Swedish", QStringLiteral("&Sueco")},
        {Language::Spanish, "&Icelandic", QStringLiteral("&Islandés")},
        {Language::Spanish, "&Norwegian", QStringLiteral("&Noruego")},
        {Language::Spanish, "&Finnish", QStringLiteral("&Finlandés")},
        {Language::Spanish, "&Danish", QStringLiteral("&Danés")},
        {Language::Italian, "&Swedish", QStringLiteral("&Svedese")},
        {Language::Italian, "&Icelandic", QStringLiteral("&Islandese")},
        {Language::Italian, "&Norwegian", QStringLiteral("&Norvegese")},
        {Language::Italian, "&Finnish", QStringLiteral("&Finlandese")},
        {Language::Italian, "&Danish", QStringLiteral("&Danese")},
        {Language::Danish, "&Simplified Chinese", QStringLiteral("&forenklet kinesisk")},
        {Language::Finnish, "&Simplified Chinese", QStringLiteral("&yksinkertaistettu kiina")},
        {Language::Icelandic, "&Simplified Chinese", QStringLiteral("&einfölduð kínverska")},
        {Language::Norwegian, "&Hindi", QStringLiteral("&hindi")},
        {Language::Norwegian, "&Simplified Chinese", QStringLiteral("&forenklet kinesisk")},
        {Language::Swedish, "&Simplified Chinese", QStringLiteral("&förenklad kinesiska")}
    };

    for (const auto& entry : expected) {
        TranslationManager::instance().set_language(entry.language);

        const QString translated = QCoreApplication::translate("UiTranslator", entry.source);

        CAPTURE(static_cast<int>(entry.language), entry.source, translated);
        REQUIRE(translated == entry.translation);
    }
}

TEST_CASE("Quick Start and FAQ help labels are translated for all supported UI languages")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt_context;

    struct ExpectedTranslation {
        Language language;
        QString quick_start_menu;
        QString faq_menu;
        QString quick_start_title;
    };

    const std::vector<ExpectedTranslation> expected = {
        {Language::English,
         QStringLiteral("&Quick Start Guide"),
         QStringLiteral("&FAQ"),
         QStringLiteral("Quick Start Guide")},
        {Language::French,
         QStringLiteral("&Guide de démarrage rapide"),
         QStringLiteral("&FAQ"),
         QStringLiteral("Guide de démarrage rapide")},
        {Language::German,
         QStringLiteral("&Schnellstartanleitung"),
         QStringLiteral("&FAQ"),
         QStringLiteral("Schnellstartanleitung")},
        {Language::Hindi,
         QStringLiteral("&त्वरित प्रारंभ मार्गदर्शिका"),
         QStringLiteral("&सामान्य प्रश्न"),
         QStringLiteral("त्वरित प्रारंभ मार्गदर्शिका")},
        {Language::Italian,
         QStringLiteral("&Guida rapida"),
         QStringLiteral("&FAQ"),
         QStringLiteral("Guida rapida")},
        {Language::Swedish,
         QStringLiteral("&Snabbstartguide"),
         QStringLiteral("&FAQ"),
         QStringLiteral("Snabbstartguide")},
        {Language::Icelandic,
         QStringLiteral("&Flýtileiðarvísir"),
         QStringLiteral("&Algengar spurningar"),
         QStringLiteral("Flýtileiðarvísir")},
        {Language::Norwegian,
         QStringLiteral("&Hurtigstartguide"),
         QStringLiteral("&FAQ"),
         QStringLiteral("Hurtigstartguide")},
        {Language::Finnish,
         QStringLiteral("&Pika-aloitusopas"),
         QStringLiteral("&FAQ"),
         QStringLiteral("Pika-aloitusopas")},
        {Language::Danish,
         QStringLiteral("&Hurtig startvejledning"),
         QStringLiteral("&FAQ"),
         QStringLiteral("Hurtig startvejledning")},
        {Language::Spanish,
         QStringLiteral("&Guía de inicio rápido"),
         QStringLiteral("&FAQ"),
         QStringLiteral("Guía de inicio rápido")},
        {Language::Dutch,
         QStringLiteral("&Snelstartgids"),
         QStringLiteral("&FAQ"),
         QStringLiteral("Snelstartgids")},
        {Language::Turkish,
         QStringLiteral("&Hızlı Başlangıç Kılavuzu"),
         QStringLiteral("&SSS"),
         QStringLiteral("Hızlı Başlangıç Kılavuzu")},
        {Language::Korean,
         QStringLiteral("&빠른 시작 가이드"),
         QStringLiteral("&FAQ"),
         QStringLiteral("빠른 시작 가이드")},
        {Language::SimplifiedChinese,
         QStringLiteral("&快速入门指南"),
         QStringLiteral("&FAQ"),
         QStringLiteral("快速入门指南")}
    };

    for (const auto& entry : expected) {
        TranslationManager::instance().set_language(entry.language);

        const auto quick_start_menu =
            QCoreApplication::translate("UiTranslator", "&Quick Start Guide");
        const auto faq_menu = QCoreApplication::translate("UiTranslator", "&FAQ");
        const auto quick_start_title =
            QCoreApplication::translate("QObject", "Quick Start Guide");

        CAPTURE(static_cast<int>(entry.language),
                quick_start_menu,
                faq_menu,
                quick_start_title);

        REQUIRE(quick_start_menu == entry.quick_start_menu);
        REQUIRE(faq_menu == entry.faq_menu);
        REQUIRE(quick_start_title == entry.quick_start_title);
    }
}

TEST_CASE("Bundled network and Explorer translations preserve Unicode", "[ui-translations]")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt;
    auto& manager = TranslationManager::instance();
    manager.initialize(qApp);
    REQUIRE(manager.available_languages().size() > 1);
    struct Message { const char* context; const char* source; };
    const Message messages[] = {
        {"MainApp", "Network Locations"},
        {"MainApp", "No network locations found"},
        {"MainApp", "Network location unavailable: %1"},
        {"MainApp", "Windows Explorer Extension"},
        {"MainApp", "Install or Repair Windows Explorer Extension..."},
        {"MainApp", "Install Windows Explorer Extension..."},
        {"MainApp", "Could not open the Windows Explorer Extension download page."},
        {"MainApp", "Could not open the Windows Explorer Extension settings."},
        {"MainApp", "Could not open the Windows Explorer Extension activity window."},
        {"UiTranslator", "E&xtensions"},
        {"UiTranslator", "Windows Explorer Extension"},
        {"UiTranslator", "Install Windows Explorer Extension..."},
        {"UiTranslator", "Settings..."},
        {"UiTranslator", "Activity Window"},
        {"UiTranslator", "&About AI File Sorter"},
    };
    for (const auto& language : manager.available_languages()) {
        if (language.id == Language::English) {
            continue;
        }
        CAPTURE(language.code.toStdString());
        QTranslator translator;
        REQUIRE(translator.load(language.resource_path));
        for (const auto& message : messages) {
            const auto translated = translator.translate(message.context, message.source);
            const auto source = QString::fromUtf8(message.source);
            CAPTURE(message.context, source.toStdString(), translated.toStdString());
            REQUIRE_FALSE(translated.isEmpty());
            CHECK_FALSE(translated.contains(QChar('?')));
            CHECK_FALSE(translated.contains(QChar(QChar::ReplacementCharacter)));
            CHECK(translated.count(QStringLiteral("%1")) == source.count(QStringLiteral("%1")));
            CHECK(translated.count(QChar('&')) == source.count(QChar('&')));
            if (source.contains(QStringLiteral("AI File Sorter"))) {
                CHECK(translated.contains(QStringLiteral("AI File Sorter")));
            }
        }
    }
}


TEST_CASE("Bundled catalogs translate previously hidden dialogs and metadata", "[ui-translations][localization-gaps]")
{
    QtAppContext qt;
    struct Message { const char* context; const char* source; };
    const Message messages[] = {
        {"FolderStructureTemplates", "Media type folders"},
        {"FolderStructureUiText", "Numbered Folder Tools"},
        {"FolderStructureUiText", "Create numbered folders, browse the archive index, and check your folder structure. Compatible with Johnny.Decimal."},
        {"FolderStructurePluginDialog", "Check for Updates"},
        {"FolderStructurePluginInstallFlow", "Activate Plugin License"},
        {"CacheMaintenanceDialog", "Clear cache"},
        {"StoragePluginDialog", "Manage Storage Plugins"},
        {"PluginPurchaseButton", "Get It"},
        {"PluginPurchaseButton", "Read more"},
        {"UiTranslator", "Manage plugins"},
        {"PluginsDialog", "Manage plugins"},
        {"PluginsDialog", "Folder structure plugins"},
        {"PluginsDialog", "Storage plugins"},
        {"VisualModelCatalog", "Qwen3.5 4B (text model)"},
        {"ReviewHistoryDialog", "Rename and Categorization History"},
    };
    for (const auto& language : TranslationManager::instance().available_languages()) {
        if (language.id == Language::English) continue;
        QTranslator translator;
        REQUIRE(translator.load(language.resource_path));
        for (const auto& message : messages) {
            const auto translated = translator.translate(message.context, message.source);
            CAPTURE(language.code.toStdString(), message.context, message.source, translated.toStdString());
            CHECK_FALSE(translated.isEmpty());
            CHECK(translated != QString::fromUtf8(message.source));
            CHECK_FALSE(translated.contains(QChar(QChar::ReplacementCharacter)));
        }
    }
}

TEST_CASE("New European UI locales persist and load their bundled resources", "[ui-locales]")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt;
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    struct LocaleCase { Language id; const char* name; const char* tag; const char* analyze; };
    const LocaleCase locales[] = {
        {Language::Portuguese, "Portuguese", "pt-PT", "Analisar pasta"},
        {Language::Polish, "Polish", "pl-PL", "Analizuj folder"},
        {Language::Russian, "Russian", "ru-RU", "Анализировать папку"},
        {Language::Ukrainian, "Ukrainian", "uk-UA", "Аналізувати теку"},
    };
    auto& manager = TranslationManager::instance();
    manager.initialize(qApp);
    REQUIRE(manager.available_languages().size() == kInterfaceLanguages.size());
    for (const auto& locale : locales) {
        CAPTURE(locale.name);
        CHECK(languageToString(locale.id) == QString::fromLatin1(locale.name));
        CHECK(languageFromString(QString::fromLatin1(locale.name)) == locale.id);
        CHECK(languageFromString(QString::fromLatin1(locale.tag)) == locale.id);
        CHECK(languageFromString(QString::fromLatin1(locale.tag).toUpper()) == locale.id);
        Settings saved;
        saved.set_language(locale.id);
        REQUIRE(saved.save());
        Settings restored;
        REQUIRE(restored.load());
        REQUIRE(restored.get_language() == locale.id);
        manager.set_language(restored.get_language());
        REQUIRE(manager.current_language() == locale.id);
        REQUIRE(QCoreApplication::translate("UiTranslator", "Analyze folder")
                == QString::fromUtf8(locale.analyze));
        const auto help = MainAppHelpActions::quick_start_markdown_for_language(locale.id);
        REQUIRE_FALSE(help.isEmpty());
        REQUIRE_FALSE(help.contains(QStringLiteral("# Quick Start Guide")));
        for (const QString& version : {QString::fromStdString(APP_VERSION.to_numeric_string()),
                                      QStringLiteral("2.0.0"),
                                      QStringLiteral("1.9.2"), QStringLiteral("1.9.1"), QStringLiteral("1.9.0")}) {
            const auto notes = WhatsNewContent::markdown_for_version(version, locale.id);
            REQUIRE_FALSE(notes.isEmpty());
            REQUIRE(notes != WhatsNewContent::markdown_for_version(version, Language::English));
        }
        for (const auto* source : {"Cancel", "Save", "&Yes", "&No"}) {
            const auto standard = QCoreApplication::translate("QPlatformTheme", source);
            REQUIRE(standard != QString::fromLatin1(source));
        }
    }
    CHECK(languageFromString(QStringLiteral("pt")) == Language::Portuguese);
    CHECK(languageFromString(QStringLiteral("not-a-language")) == Language::English);
    CHECK(languageFromString(QStringLiteral("zh-Hans")) == Language::SimplifiedChinese);
    CHECK(languageFromString(QStringLiteral("no")) == Language::Norwegian);
    manager.set_language(Language::English);
}

TEST_CASE("New European UI language actions update the real main window", "[ui-locales]")
{
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", preferred_qt_test_platform());
    QtAppContext qt;
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_language(Language::English);
    TranslationManager::instance().initialize_for_app(qApp, Language::English);
    MainApp window(settings, /*development_mode=*/false, /*test_mode=*/true);
    const auto category_language = settings.get_category_language();
    QActionGroup* languages = nullptr;
    for (auto* group : window.findChildren<QActionGroup*>()) {
        if (group->actions().size() == static_cast<int>(kInterfaceLanguages.size())) languages = group;
    }
    REQUIRE(languages != nullptr);
    for (const Language language : {Language::Portuguese, Language::Polish, Language::Russian, Language::Ukrainian}) {
        auto* action = static_cast<QAction*>(nullptr);
        for (auto* candidate : languages->actions()) {
            if (candidate->data().toInt() == static_cast<int>(language)) action = candidate;
        }
        REQUIRE(action != nullptr);
        REQUIRE_FALSE(action->text().isEmpty());
        action->trigger();
        CHECK(settings.get_language() == language);
        CHECK(settings.get_category_language() == category_language);
        CHECK(languages->checkedAction() == action);
        CHECK(TranslationManager::instance().current_language() == language);
        CHECK(MainAppTestAccess::analyze_button_text(window)
              == QCoreApplication::translate("UiTranslator", "Analyze folder"));
    }
    TranslationManager::instance().set_language(Language::English);
}

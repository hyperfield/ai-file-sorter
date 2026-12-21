#include "PdfPageOcr.hpp"

#include "Logger.hpp"
#include "Utils.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLocale>
#include <QStandardPaths>
#include <tesseract/baseapi.h>
#include <tesseract/ocrclass.h>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <vector>

namespace {
struct OcrConfiguration {
    QString data_directory;
    std::string languages;
};

QString data_directory()
{
    if (const auto configured = Utils::getenv_utf8("TESSDATA_PREFIX"); configured && !configured->empty()) {
        return QDir(QString::fromStdString(*configured)).absolutePath();
    }
    QStringList candidates;
    const auto application_path = QCoreApplication::instance() ? QCoreApplication::applicationDirPath() : QString();
    if (!application_path.isEmpty()) {
        const QDir application_dir(application_path);
        candidates.append(application_dir.filePath(QStringLiteral("tessdata")));
#ifdef Q_OS_MACOS
        candidates.append(application_dir.filePath(QStringLiteral("../Resources/tessdata")));
#endif
    }
#ifdef Q_OS_MACOS
    candidates.append(QStringLiteral("/opt/homebrew/share/tessdata"));
    candidates.append(QStringLiteral("/usr/local/share/tessdata"));
#endif
    for (const auto& location : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation)) {
        const QDir share(location);
        candidates.append(share.filePath(QStringLiteral("tessdata")));
        candidates.append(share.filePath(QStringLiteral("tesseract-ocr/5/tessdata")));
        candidates.append(share.filePath(QStringLiteral("tesseract-ocr/tessdata")));
        candidates.append(share.filePath(QStringLiteral("tesseract/tessdata")));
    }
    for (const auto& candidate : candidates) {
        if (QFileInfo::exists(QDir(candidate).filePath(QStringLiteral("eng.traineddata")))) {
            return QDir(candidate).absolutePath();
        }
    }
    // Let Tesseract use its package-configured location if it is elsewhere.
    return {};
}

std::string default_languages(const QString& directory)
{
    // Include the system's language when its recognition model is installed.
    // These codes account for Tesseract's filename conventions.
    struct LocaleLanguage { const char* locale; const char* model; };
    constexpr std::array<LocaleLanguage, 20> languages{{
        {"da", "dan"}, {"de", "deu"}, {"es", "spa"}, {"fi", "fin"},
        {"fr", "fra"}, {"hi", "hin"}, {"is", "isl"}, {"it", "ita"},
        {"ko", "kor"}, {"nb", "nor"}, {"nn", "nor"}, {"nl", "nld"},
        {"no", "nor"}, {"pl", "pol"}, {"pt", "por"}, {"ru", "rus"},
        {"sv", "swe"}, {"tr", "tur"}, {"uk", "ukr"}, {"zh", "chi_sim"},
    }};
    if (!directory.isEmpty()) {
        const auto locale = QLocale::system().name().section(QLatin1Char('_'), 0, 0);
        const auto language = std::find_if(languages.begin(), languages.end(), [&](const auto& candidate) {
            return locale == QLatin1String(candidate.locale);
        });
        if (language != languages.end()) {
            const auto model = QString::fromLatin1(language->model);
            if (QFileInfo::exists(QDir(directory).filePath(model + QStringLiteral(".traineddata")))) {
                return std::string(language->model) + "+eng";
            }
        }
    }
    return "eng";
}

OcrConfiguration configuration()
{
    OcrConfiguration config;
    config.data_directory = data_directory();
    const auto languages = Utils::getenv_utf8("AI_FILE_SORTER_OCR_LANGUAGES");
    config.languages = languages && !languages->empty() ? *languages : default_languages(config.data_directory);
    return config;
}

bool read_training_data(const char* filename, std::vector<char>* data)
{
    // Qt opens UTF-8 paths on Windows as well as on Unix, including paths to
    // language data in an installation directory containing non-ASCII names.
    QFile file(QString::fromUtf8(filename));
    if (!file.open(QIODevice::ReadOnly)) return false;
    const auto bytes = file.readAll();
    if (file.error() != QFileDevice::NoError || bytes.isEmpty()) return false;
    data->assign(bytes.begin(), bytes.end());
    return true;
}

void check_stopped(const std::function<bool()>& should_stop)
{
    if (should_stop && should_stop()) throw std::runtime_error("Document analysis cancelled.");
}

bool has_visible_content(const QImage& image)
{
    // A uniformly colored raster has nothing to recognize. This also avoids
    // initializing the engine for blank separator pages in scanned documents.
    const auto background = image.constScanLine(0)[0];
    for (int row = 0; row < image.height(); ++row) {
        const auto* pixels = image.constScanLine(row);
        if (std::any_of(pixels, pixels + image.width(), [background](unsigned char pixel) {
            return pixel != background;
        })) return true;
    }
    return false;
}

std::unique_ptr<tesseract::TessBaseAPI> initialize_engine()
{
    const auto config = configuration();
    const auto directory = QDir::toNativeSeparators(config.data_directory).toUtf8();
    auto engine = std::make_unique<tesseract::TessBaseAPI>();
    if (engine->Init(directory.isEmpty() ? nullptr : directory.constData(), 0,
            config.languages.c_str(), tesseract::OEM_LSTM_ONLY, nullptr, 0, nullptr, nullptr,
            false, read_training_data) != 0) {
        throw std::runtime_error("Could not initialize PDF OCR for language(s) '" + config.languages +
                                 "'. Check the Tesseract language data installation.");
    }
    std::vector<std::string> loaded;
    engine->GetLoadedLanguagesAsVector(&loaded);
    // Tesseract may report success even when one requested language failed.
    for (const auto& language : QString::fromStdString(config.languages).split(QLatin1Char('+'))) {
        if (std::find(loaded.begin(), loaded.end(), language.toStdString()) == loaded.end()) {
            throw std::runtime_error("PDF OCR language data is missing for '" + language.toStdString() + "'.");
        }
    }
    const QDir installed_data(QString::fromUtf8(engine->GetDatapath()));
    const bool has_orientation_data = QFileInfo::exists(installed_data.filePath(QStringLiteral("osd.traineddata")));
    engine->SetPageSegMode(has_orientation_data ? tesseract::PSM_AUTO_OSD : tesseract::PSM_AUTO);
    if (auto logger = Logger::get_logger("core_logger")) {
        logger->info("Initialized local PDF OCR with Tesseract (languages: {})", config.languages);
    }
    return engine;
}
} // namespace

PdfPageOcr::PdfPageOcr() = default;
PdfPageOcr::~PdfPageOcr() = default;

std::optional<std::string> PdfPageOcr::recognize(const QImage& image, int dpi, int timeout_ms,
                                                 const std::function<bool()>& should_stop)
{
    check_stopped(should_stop);
    const QImage grayscale = image.convertToFormat(QImage::Format_Grayscale8);
    if (grayscale.isNull()) return std::nullopt;
    if (!has_visible_content(grayscale)) return std::string();
    if (!engine_) engine_ = initialize_engine();
    check_stopped(should_stop);

    engine_->SetImage(grayscale.constBits(), grayscale.width(), grayscale.height(),
                      1, static_cast<int>(grayscale.bytesPerLine()));
    engine_->SetSourceResolution(dpi);
    tesseract::ETEXT_DESC monitor;
    auto stop = should_stop;
    monitor.cancel_this = &stop;
    monitor.cancel = [](void* context, int) {
        const auto& cancelled = *static_cast<const std::function<bool()>*>(context);
        return cancelled && cancelled();
    };
    monitor.set_deadline_msecs(timeout_ms);
    const int status = engine_->Recognize(&monitor);
    check_stopped(should_stop);
    if (status != 0 || monitor.deadline_exceeded()) {
        if (auto logger = Logger::get_logger("core_logger")) {
            logger->warn("PDF page OCR {}", monitor.deadline_exceeded() ? "exceeded its recognition deadline" : "failed");
        }
        engine_->Clear();
        return std::nullopt;
    }
    std::unique_ptr<tesseract::ResultIterator> iterator(engine_->GetIterator());
    const bool empty = !iterator || iterator->Empty(tesseract::RIL_WORD);
    iterator.reset();
    if (empty) {
        engine_->Clear();
        return std::string();
    }
    std::unique_ptr<char[]> recognized(engine_->GetUTF8Text());
    engine_->Clear();
    if (!recognized) return std::nullopt;
    return std::string(recognized.get());
}

std::string PdfPageOcr::configuration_id()
{
    const auto config = configuration();
    return std::string(tesseract::TessBaseAPI::Version()) + ":" + config.languages + ":" + config.data_directory.toStdString();
}

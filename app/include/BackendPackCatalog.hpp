#pragma once

#include <QString>
#include <QStringList>
#include <filesystem>
#include <vector>

/** @brief A compatible runtime pack containing CPU fallback and an optional GPU backend. */
struct BackendPack {
    QString id;
    QString download_url;
    qint64 installed_bytes{0};
    int minimum_cuda_driver{0};
};

/** @brief Reads the runtime identities shipped with a Light application build. */
class BackendPackCatalog {
public:
    /**
     * @brief Loads compatible packs and constructs release-specific download URLs.
     * @param directory Executable directory; macOS bundles resolve metadata from Resources.
     * @param base_url Download endpoint base URL, or empty for the configured default.
     * @throws std::runtime_error When the bundled manifest is missing or invalid.
     */
    explicit BackendPackCatalog(const std::filesystem::path& directory, QString base_url = {});
    /** @brief Returns the immutable manifest fingerprint used to address compatible downloads. */
    const QString& build_id() const { return build_id_; }
    /** @brief Returns packs available for this build, before hardware filtering. */
    const std::vector<BackendPack>& packs() const { return packs_; }
    /** @brief Lists supported backend families for this release's platform, including missing packs. */
    QStringList backend_ids() const;
    /** @brief Returns the environment override or compiled backend download endpoint. */
    static QString download_base_url();
    /** @brief Checks the core runtime against its release manifest.
     * @param directory Installed runtime directory.
     * @param manifest_path Bundled manifest file.
     */
    static bool matches_runtime(const std::filesystem::path& directory,
                                const std::filesystem::path& manifest_path);

private:
    QString build_id_;
    QString architecture_;
    std::vector<BackendPack> packs_;
};

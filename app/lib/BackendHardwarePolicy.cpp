#include "BackendHardwarePolicy.hpp"
#include "BackendMaintenance.hpp"
#include "BackendPackCatalog.hpp"
#include <QStringList>
#include <algorithm>

bool BackendHardwarePolicy::supports(const BackendPack& pack, const BackendHardwareSupport& hardware)
{
    if (pack.id == "cpu") return true;
    if (pack.id == "metal") return hardware.metal;
    if (pack.id == "cuda") return hardware.cuda && hardware.cuda_driver_version >= pack.minimum_cuda_driver;
    return pack.id == "vulkan" && hardware.vulkan;
}

QStringList BackendHardwarePolicy::supported(const BackendPackCatalog& catalog, const BackendHardwareSupport& hardware)
{
    QStringList result;
    for (const auto* id : {"metal", "cuda", "vulkan", "cpu"}) {
        const auto found = std::find_if(catalog.packs().begin(), catalog.packs().end(), [&](const auto& pack) { return pack.id == id; });
        if (found != catalog.packs().end() && supports(*found, hardware)) result.append(id);
    }
    return result;
}

bool BackendHardwarePolicy::needs_attention(const BackendMaintenance& maintenance, const BackendPackCatalog& catalog,
                                           const BackendHardwareSupport& hardware)
{
    const auto installed = catalog.backend_ids();
    if (std::none_of(installed.begin(), installed.end(), [&](const auto& id) { return maintenance.installed(id); })) return false;
    const auto available = supported(catalog, hardware);
    if (!available.isEmpty() && !maintenance.installed(available.front())) return true;
    return std::any_of(installed.begin(), installed.end(), [&](const auto& id) {
        return maintenance.installed(id) && !available.contains(id);
    });
}

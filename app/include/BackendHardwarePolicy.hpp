#pragma once
#include "BackendHardwareProbe.hpp"
#include <QString>
#include <QStringList>

struct BackendPack;
class BackendPackCatalog;
class BackendMaintenance;

/** @brief Pure hardware recommendations shared by setup, management and startup checks. */
namespace BackendHardwarePolicy {
/** @brief Checks this pack's driver/device requirements.
 * @param pack Available release pack.
 * @param hardware Current driver/device support.
 */
bool supports(const BackendPack& pack, const BackendHardwareSupport& hardware);
/** @brief Returns supported backend identifiers in preference order.
 * @param catalog Available release packs.
 * @param hardware Current hardware support.
 */
QStringList supported(const BackendPackCatalog& catalog, const BackendHardwareSupport& hardware);
/** @brief Reports whether installed backends could be improved or no longer match this computer.
 * @param maintenance Installed and queued backend inventory.
 * @param catalog Available release packs.
 * @param hardware Current hardware support.
 */
bool needs_attention(const BackendMaintenance& maintenance, const BackendPackCatalog& catalog,
                     const BackendHardwareSupport& hardware);
}

#pragma once

/** @brief Tests whether the current Mac provides a usable Metal command queue and memory budget.
 * @return True when a default Metal device is usable for local inference.
 */
bool has_usable_metal_device();

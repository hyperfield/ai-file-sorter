#pragma once
#include <string>
#include <string_view>

struct llama_model;

/** @brief Release-matched native helpers exported by the optional Linux runtime. */
extern "C" {
/** @brief Formats the loaded model's chat prompt.
 * @param model Loaded model.
 * @param system Optional system message.
 * @param user Complete user message.
 * @return Generation-ready prompt.
 */
std::string aifs_chat_format(const llama_model* model, std::string_view system, std::string_view user);
/** @brief Renders an explicit chat template with thinking disabled.
 * @param source Template source.
 * @param system Optional system message.
 * @param user Complete user message.
 * @return Generation-ready prompt.
 */
std::string aifs_chat_render(std::string_view source, std::string_view system, std::string_view user);
/** @brief Compiles a JSON schema using the matching runtime's native grammar code.
 * @param source JSON schema source.
 * @return Native grammar text.
 */
std::string aifs_schema_compile(std::string_view source);
}

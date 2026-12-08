#include "NativeChatTemplate.hpp"
#include "NativeBackendBridge.hpp"
#include "NativeJsonSchemaGrammar.hpp"

extern "C" std::string aifs_chat_format(const llama_model* model, std::string_view system, std::string_view user)
{
    return NativeChatTemplate::format(model, system, user);
}

extern "C" std::string aifs_chat_render(std::string_view source, std::string_view system, std::string_view user)
{
    return NativeChatTemplate::render(source, system, user);
}

extern "C" std::string aifs_schema_compile(std::string_view source)
{
    return NativeJsonSchemaGrammar::compile(source);
}

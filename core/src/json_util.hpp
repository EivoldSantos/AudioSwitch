#pragma once

#include <cstdlib>
#include <cstring>
#include <string>

#include <nlohmann/json.hpp>

namespace audioswitch {

using json = nlohmann::json;

inline json failure(const char *code, const std::string &message) {
    return {{"schemaVersion", 1}, {"ok", false}, {"error", {{"code", code}, {"message", message}}}};
}

// Copia o JSON para memoria do chamador. Quem recebe libera com as_string_free.
inline char *copy_json(const json &value) {
    const auto text = value.dump(-1, ' ', false, json::error_handler_t::replace);
    auto *buffer = static_cast<char *>(std::malloc(text.size() + 1));
    if (buffer) {
        std::memcpy(buffer, text.c_str(), text.size() + 1);
    }
    return buffer;
}

// Executa a operacao e converte qualquer excecao em envelope JSON v1.
template <typename Operation>
char *guarded(Operation &&operation) {
    try {
        return copy_json(operation());
    } catch (...) {
        try {
            return copy_json(failure("internal_error", "Native operation failed"));
        } catch (...) {
            return nullptr;
        }
    }
}

}  // namespace audioswitch

#pragma once

#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <typeinfo>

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
    } catch (const json::parse_error &error) {
        return copy_json(failure("invalid_request", std::string("JSON parse error: ") + error.what()));
    } catch (const json::out_of_range &error) {
        return copy_json(failure("invalid_request", std::string("Missing field: ") + error.what()));
    } catch (const json::type_error &error) {
        return copy_json(failure("invalid_request", std::string("Invalid field type: ") + error.what()));
    } catch (const std::exception &error) {
        std::string message = error.what();
        if (message.size() > 400) message.resize(400);
        return copy_json(failure("internal_error", std::string(typeid(error).name()) + ": " + message));
    } catch (...) {
        try {
            return copy_json(failure("internal_error", "Native operation failed"));
        } catch (...) {
            return nullptr;
        }
    }
}

}  // namespace audioswitch

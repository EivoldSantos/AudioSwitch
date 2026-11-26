#pragma once

// Publicacao atomica no mesmo volume: staging + rename/replace no Windows.
// Falha de disco, destino ocupado ou colisao sem autorizacao conserva o arquivo ja publicado.

#include <string>

namespace audioswitch::mux {

struct PublishRequest {
    std::string staging;
    std::string destination;
    bool overwrite = false;
};

struct PublishResult {
    bool ok = false;
    std::string error;
    std::string error_code;
    std::string destination;
};

// Nome do temporario no mesmo diretorio do destino (mesmo volume).
std::string staging_path(const std::string &destination);

bool remove_file(const std::string &path);
bool file_exists(const std::string &path);

PublishResult publish(const PublishRequest &request);

}  // namespace audioswitch::mux

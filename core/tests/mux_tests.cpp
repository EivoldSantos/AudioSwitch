// Testes da publicacao atomica. Sem FFmpeg.
// A paridade de inventario contra o AVSync.py esta em tests/characterization/mux_parity.py.

#include <cstdio>
#include <fstream>
#include <string>

#include "commit.hpp"

namespace mux = audioswitch::mux;

static int failures = 0;

#define CHECK(condition)                                                              \
    do {                                                                              \
        if (!(condition)) {                                                           \
            std::printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #condition);        \
            ++failures;                                                               \
        }                                                                             \
    } while (0)

static std::string write_file(const std::string &path, const std::string &contents) {
    std::ofstream out(path, std::ios::binary);
    out << contents;
    return path;
}

static std::string read_file(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

static void test_publish_new_and_collision() {
    const std::string dest = "mux_tests_out.bin";
    const std::string staging = mux::staging_path(dest);
    mux::remove_file(dest);
    mux::remove_file(staging);
    write_file(staging, "primeiro");

    auto first = mux::publish({staging, dest, false});
    CHECK(first.ok);
    CHECK(read_file(dest) == "primeiro");
    CHECK(!mux::file_exists(staging));

    write_file(staging, "segundo");
    auto denied = mux::publish({staging, dest, false});
    CHECK(!denied.ok);
    CHECK(denied.error_code == "output_exists");
    CHECK(read_file(dest) == "primeiro");
    CHECK(mux::file_exists(staging));

    auto replaced = mux::publish({staging, dest, true});
    CHECK(replaced.ok);
    CHECK(read_file(dest) == "segundo");
    CHECK(!mux::file_exists(staging));

    mux::remove_file(dest);
}

static void test_missing_staging() {
    auto missing = mux::publish({"mux_tests_missing.bin.as-tmp", "mux_tests_missing.bin", true});
    CHECK(!missing.ok);
    CHECK(missing.error_code == "staging_missing");
}

int main() {
    test_publish_new_and_collision();
    test_missing_staging();
    if (failures) {
        std::printf("%d verificacao(oes) falharam\n", failures);
        return 1;
    }
    std::printf("mux: todas as verificacoes passaram\n");
    return 0;
}

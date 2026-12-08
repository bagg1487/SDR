#include "app.h"
#include <cstdio>
#include <cstring>

volatile std::sig_atomic_t running = 1;

void stop_program(int) {
    running = 0;
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 4 ||
        (std::strcmp(argv[1], "tx") && std::strcmp(argv[1], "rx")) ||
        (argc > 3 && std::strcmp(argv[3], "bpsk") &&
                     std::strcmp(argv[3], "qpsk"))) {
        std::printf("Запуск: %s tx|rx [uri] [bpsk|qpsk]\n", argv[0]);
        return 1;
    }

    Config config;
    config.tx = std::strcmp(argv[1], "tx") == 0;
    config.qpsk = argc > 3 && std::strcmp(argv[3], "qpsk") == 0;
    if (argc > 2) config.uri = argv[2];

    std::signal(SIGINT, stop_program);
    std::signal(SIGTERM, stop_program);

    if (!config.tx) return run_gui(config);

    Shared shared;
    run_sdr(config, shared);
    return shared.data.failed ? 1 : 0;
}
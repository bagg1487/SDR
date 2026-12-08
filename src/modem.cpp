#include "app.h"
#include <cstdlib>
#include <fstream>
#include <stdexcept>

std::vector<std::int16_t> make_tx(std::size_t mtu, bool qpsk) {
    if (mtu < HDR + SPS) throw std::runtime_error("Invalid TX MTU");

    std::vector<std::int16_t> buf(2 * mtu, 0);
    std::ofstream file(qpsk ? "bits_qpsk.txt" : "bits_bpsk.txt");
    if (!file) throw std::runtime_error("Cannot open bits file");

    std::srand(12345);
    for (std::size_t k = 0; k < (mtu - HDR) / SPS; k++) {
        for (int c = 0; c < (qpsk ? 2 : 1); c++) {
            int bit = std::rand() % 2;
            file.put('0' + bit);
            for (int j = 0; j < SPS; j++)
                buf[2 * (HDR + k * SPS + j) + c] = (2 * bit - 1) * AMP;
        }
    }

    file.close();
    if (!file) throw std::runtime_error("Cannot write bits file");
    return buf;
}
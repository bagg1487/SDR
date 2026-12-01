#include "app.h"
#include <algorithm>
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

Frame matched_filter(Filter &filter, const std::int16_t *buf, std::size_t n) {
    Frame frame;
    frame.first = filter.total;
    frame.valid = filter.total < SPS - 1
        ? std::min<std::size_t>(n, SPS - 1 - filter.total) : 0;
    frame.raw.resize(n);
    frame.filtered.resize(n);

    for (std::size_t i = 0; i < n; i++) {
        IQ sample(buf[2 * i] / 32768.0f, buf[2 * i + 1] / 32768.0f);
        filter.sum += sample - filter.memory[filter.cursor];
        filter.memory[filter.cursor] = sample;
        filter.cursor = (filter.cursor + 1) % SPS;
        frame.raw[i] = sample;
        frame.filtered[i] = filter.sum / float(SPS);
    }

    filter.total += n;
    return frame;
}

std::vector<IQ> select_symbols(const Frame &frame, int &phase, bool automatic) {
    phase = std::clamp(phase, 0, SPS - 1);

    if (automatic) {
        std::array<double, SPS> power{};
        std::array<std::size_t, SPS> count{};

        for (std::size_t i = frame.valid; i < frame.filtered.size(); i++) {
            int p = (frame.first + i) % SPS;
            power[p] += std::norm(frame.filtered[i]);
            count[p]++;
        }

        double best = -1;
        for (int p = 0; p < SPS; p++) {
            if (count[p] && power[p] / count[p] > best) {
                best = power[p] / count[p];
                phase = p;
            }
        }
    }

    std::vector<IQ> symbols;
    for (std::size_t i = frame.valid; i < frame.filtered.size(); i++)
        if ((frame.first + i) % SPS == std::uint64_t(phase))
            symbols.push_back(frame.filtered[i]);

    return symbols;
}
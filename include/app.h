#pragma once
#include <array>
#include <atomic>
#include <complex>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

constexpr int SPS = 10, HDR = 6, AMP = 1500 << 4;
constexpr double SAMPLE_RATE = 3000000;

using IQ = std::complex<float>;

struct Config {
    std::string uri = "usb:3.12.5";
    bool tx = false;
    bool qpsk = false;
};

struct Filter {
    std::array<IQ, SPS> memory{};
    IQ sum{};
    std::size_t cursor = 0;
    std::uint64_t total = 0;
};

struct Frame {
    std::vector<IQ> raw, filtered;
    std::uint64_t first = 0;
    std::size_t valid = 0;
};

struct Snapshot {
    Frame frame;
    std::string status = "Connecting...";
    std::uint64_t buffers = 0;
    long long time = 0, diff = 0;
    int samples = 0;
    bool finished = false, failed = false;
};

struct Shared {
    std::atomic<bool> stop{false};
    std::mutex mutex;
    Snapshot data;
};

extern volatile std::sig_atomic_t running;

std::vector<std::int16_t> make_tx(std::size_t mtu, bool qpsk);
Frame matched_filter(Filter &filter, const std::int16_t *buf, std::size_t n);
std::vector<IQ> select_symbols(const Frame &frame, int &phase, bool automatic);
void run_sdr(const Config &config, Shared &shared);
int run_gui(const Config &config);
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
constexpr float DEFAULT_RX_GAIN = 45;

using IQ = std::complex<float>;

struct Config {
    std::string uri = "usb:3.12.5";
    bool tx = false;
    bool qpsk = false;
};

struct RxOptions {
    bool qpsk = false, timing = true, frequency = true;
    int phase = SPS - 1;

    bool operator==(const RxOptions &other) const {
        return qpsk == other.qpsk && timing == other.timing &&
               frequency == other.frequency && phase == other.phase;
    }
};

struct Filter {
    std::array<IQ, SPS> memory{};
    IQ sum{};
    std::size_t cursor = 0;
    IQ push(IQ sample);
};

struct Symbol {
    double position;
    IQ filtered;
    IQ corrected;
};

struct Frame {
    std::vector<IQ> raw, filtered;
    std::vector<Symbol> symbols;
    double coarse_hz = 0, fine_hz = 0, sps = SPS;
    bool carrier_found = false;
};

class Receiver {
public:
    Frame process(const std::int16_t *buf, std::size_t n,
                  const RxOptions &options);

private:
    static constexpr int history_size = 2 * SPS + 4;
    IQ interpolate(double index) const;

    Filter filter;
    std::array<IQ, history_size> history{};
    std::uint64_t total = 0;

    double coarse_hz = 0, coarse_phase = 0;
    float signal_power = 0, envelope = 0;
    bool carrier_found = false;
    int quiet = 2 * SPS;

    std::array<double, SPS> phase_power{};
    int acquisition_samples = 0;
    double next = -1, previous = -1, period = SPS;

    double phase = 0, fine = 0;
    bool phase_ready = false;
};

struct Snapshot {
    Frame frame;
    RxOptions options;
    std::string status = "Connecting...";
    std::uint64_t buffers = 0, frame_buffer = 0;
    long long time = 0, diff = 0;
    int samples = 0;
    bool finished = false, failed = false;

    float gain_min = 0, gain_max = 0, gain_applied = DEFAULT_RX_GAIN;
    bool gain_available = false, recording = false;
    std::uint64_t recorded_samples = 0;
    std::string gain_error, record_error, record_path;
};

struct Shared {
    std::atomic<bool> stop{false};
    std::mutex mutex;
    RxOptions options;
    float requested_gain = DEFAULT_RX_GAIN;
    bool record = false;
    Snapshot data;
};

extern volatile std::sig_atomic_t running;

std::vector<std::int16_t> make_tx(std::size_t mtu, bool qpsk);
void run_sdr(const Config &config, Shared &shared);
int run_gui(const Config &config);
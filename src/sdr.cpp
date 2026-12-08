#include "app.h"
#include <SoapySDR/Device.h>
#include <SoapySDR/Errors.h>
#include <SoapySDR/Formats.h>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <utility>

static void check(int code, const char *step) {
    if (code)
        throw std::runtime_error(
            std::string(step) + ": " + SoapySDRDevice_lastError());
}

static void set_error(Shared &shared, const std::string &text) {
    std::fprintf(stderr, "%s\n", text.c_str());
    std::lock_guard<std::mutex> lock(shared.mutex);
    shared.data.status = text;
    shared.data.failed = true;
}

struct Recording {
    FILE *file = nullptr;
    unsigned index = 1;
    std::string path, error;
    std::uint64_t samples = 0;

    void start() {
        error.clear();
        for (; index <= 99999; ++index) {
            char name[32];
            std::snprintf(name, sizeof(name), "rxdata_%03u.pcm", index);
            file = std::fopen(name, "wbx");

            if (file) {
                path = name;
                samples = 0;
                ++index;
                return;
            }

            if (errno != EEXIST) {
                error = std::string("Open PCM: ") + std::strerror(errno);
                return;
            }
        }

        error = "No free PCM filename";
    }

    void stop() {
        if (file && std::fclose(file) != 0 && error.empty())
            error = std::string("Close PCM: ") + std::strerror(errno);
        file = nullptr;
    }

    void append(const std::int16_t *buffer, std::size_t n) {
        if (!file) return;

        std::size_t written = std::fwrite(buffer, 2 * sizeof(*buffer), n, file);
        samples += written;
        if (written != n) {
            error = "Cannot write IQ samples";
            stop();
        }
    }
};

static float read_gain(SoapySDRDevice *sdr, float fallback) {
    double gain = SoapySDRDevice_getGain(sdr, SOAPY_SDR_RX, 0);
    return SoapySDRDevice_lastStatus() || !std::isfinite(gain) ? fallback : float(gain);
}

void run_sdr(const Config &config, Shared &shared) {
    SoapySDRDevice *sdr = nullptr;
    SoapySDRStream *rx = nullptr, *tx = nullptr;
    Recording capture;
    bool rx_on = false, tx_on = false;

    try {
        SoapySDRKwargs args{};
        SoapySDRKwargs_set(&args, "driver", "plutosdr");
        SoapySDRKwargs_set(&args, "uri", config.uri.c_str());
        SoapySDRKwargs_set(&args, "direct", "1");
        SoapySDRKwargs_set(&args, "timestamp_every", "1920");
        SoapySDRKwargs_set(&args, "loopback", "0");

        sdr = SoapySDRDevice_make(&args);
        std::string open_error = sdr ? "" : SoapySDRDevice_lastError();
        SoapySDRKwargs_clear(&args);
        if (!sdr) throw std::runtime_error("Connection: " + open_error);

        check(SoapySDRDevice_setSampleRate(sdr, SOAPY_SDR_RX, 0, SAMPLE_RATE), "RX rate");
        check(SoapySDRDevice_setSampleRate(sdr, SOAPY_SDR_TX, 0, SAMPLE_RATE), "TX rate");
        check(SoapySDRDevice_setFrequency(
            sdr, SOAPY_SDR_RX, 0, config.tx ? 820e6 : 810e6, nullptr), "RX frequency");
        check(SoapySDRDevice_setFrequency(
            sdr, SOAPY_SDR_TX, 0, config.tx ? 810e6 : 820e6, nullptr), "TX frequency");

        SoapySDRRange gain_range{};
        bool gain_available = false;
        std::string gain_error;
        float requested_gain = DEFAULT_RX_GAIN;

        if (!config.tx) {
            gain_range = SoapySDRDevice_getGainRange(sdr, SOAPY_SDR_RX, 0);
            if (!SoapySDRDevice_lastStatus() && std::isfinite(gain_range.minimum) &&
                std::isfinite(gain_range.maximum) && gain_range.maximum > gain_range.minimum) {
                gain_available = true;
                requested_gain = float(std::clamp(double(requested_gain),
                    gain_range.minimum, gain_range.maximum));

                if (SoapySDRDevice_hasGainMode(sdr, SOAPY_SDR_RX, 0) &&
                    SoapySDRDevice_setGainMode(sdr, SOAPY_SDR_RX, 0, false)) {
                    gain_error = std::string("Manual gain: ") + SoapySDRDevice_lastError();
                    gain_available = false;
                }
            } else {
                gain_error = "RX gain range unavailable";
            }
        }

        check(SoapySDRDevice_setGain(sdr, SOAPY_SDR_RX, 0, requested_gain), "RX gain");
        check(SoapySDRDevice_setGain(sdr, SOAPY_SDR_TX, 0, 45), "TX gain");

        if (!config.tx) {
            const float applied = read_gain(sdr, requested_gain);
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.requested_gain = requested_gain;
            shared.data.gain_min = float(gain_range.minimum);
            shared.data.gain_max = float(gain_range.maximum);
            shared.data.gain_applied = applied;
            shared.data.gain_available = gain_available;
            shared.data.gain_error = gain_error;
        }

        std::size_t channel = 0;
        rx = SoapySDRDevice_setupStream(
            sdr, SOAPY_SDR_RX, SOAPY_SDR_CS16, &channel, 1, nullptr);
        if (!rx) throw std::runtime_error(
            std::string("RX stream: ") + SoapySDRDevice_lastError());

        tx = SoapySDRDevice_setupStream(
            sdr, SOAPY_SDR_TX, SOAPY_SDR_CS16, &channel, 1, nullptr);
        if (!tx) throw std::runtime_error(
            std::string("TX stream: ") + SoapySDRDevice_lastError());

        std::size_t nr = SoapySDRDevice_getStreamMTU(sdr, rx);
        check(SoapySDRDevice_lastStatus(), "RX MTU");
        std::size_t nt = SoapySDRDevice_getStreamMTU(sdr, tx);
        check(SoapySDRDevice_lastStatus(), "TX MTU");
        if (!nr || nt < HDR + SPS) throw std::runtime_error("Invalid MTU");

        std::vector<std::int16_t> rxbuf(2 * nr);
        auto txbuf = make_tx(nt, config.qpsk);

        check(SoapySDRDevice_activateStream(sdr, rx, 0, 0, 0), "Start RX");
        rx_on = true;
        check(SoapySDRDevice_activateStream(sdr, tx, 0, 0, 0), "Start TX");
        tx_on = true;

        void *rb[] = {rxbuf.data()};
        const void *tb[] = {txbuf.data()};

        Receiver receiver;
        RxOptions active_options;
        std::uint64_t count = 0;
        long long last = 0;
        int previous_samples = 0;
        bool have_time = false;

        std::printf("MTU RX: %zu, TX: %zu\n", nr, nt);

        const auto stop_requested = [&] {
            return shared.stop || (config.tx && !running);
        };

        while (!stop_requested()) {
            RxOptions options;
            if (!config.tx) {
                float gain;
                bool record;
                {
                    std::lock_guard<std::mutex> lock(shared.mutex);
                    options = shared.options;
                    gain = shared.requested_gain;
                    record = shared.record;
                }

                if (gain_available && std::isfinite(gain) && gain != requested_gain) {
                    requested_gain = gain;
                    double value = std::clamp(double(gain), gain_range.minimum,
                                              gain_range.maximum);

                    if (gain_range.step > 0) {
                        value = gain_range.minimum + gain_range.step *
                                std::round((value - gain_range.minimum) / gain_range.step);
                        value = std::clamp(value, gain_range.minimum, gain_range.maximum);
                    }

                    const int status = SoapySDRDevice_setGain(sdr, SOAPY_SDR_RX, 0, value);
                    const std::string error = status ? SoapySDRDevice_lastError() : "";
                    const float applied = status ? 0 : read_gain(sdr, float(value));

                    std::lock_guard<std::mutex> lock(shared.mutex);
                    shared.data.gain_error = error;
                    if (!status) {
                        receiver = Receiver{};
                        shared.data.frame = Frame{};
                        shared.data.gain_applied = applied;
                    }
                }

                if (record != bool(capture.file)) {
                    if (record) capture.start();
                    else capture.stop();

                    std::lock_guard<std::mutex> lock(shared.mutex);
                    shared.data.recording = bool(capture.file);
                    shared.data.recorded_samples = capture.samples;
                    shared.data.record_path = capture.path;
                    shared.data.record_error = capture.error;
                    if (record && !capture.file) shared.record = false;
                }
            }

            int flags = 0;
            long long time = 0;
            int n = SoapySDRDevice_readStream(
                sdr, rx, rb, nr, &flags, &time, 400000);

            if (stop_requested()) break;
            if (n == SOAPY_SDR_TIMEOUT || n == 0) continue;
            if (n < 0) throw std::runtime_error("RX error: " + std::to_string(n));
            if (!(flags & SOAPY_SDR_HAS_TIME))
                throw std::runtime_error("RX timestamp is missing");

            long long diff = time - last;
            bool gap = have_time && std::llabs(diff -
                std::llround(previous_samples * 1e9 / SAMPLE_RATE)) > 250;

            if (count % 256 == 0)
                std::printf(
                    "Buffer: %llu - Samples: %d, Flags: %d, Time: %lld, TimeDiff: %lld\n",
                    static_cast<unsigned long long>(count), n, flags, time, diff);

            last = time;
            previous_samples = n;
            have_time = true;

            long long tx_time = time + 4000000LL;
            txbuf[0] = txbuf[1] = txbuf[10] = txbuf[11] = -1;
            for (int j = 0; j < 8; j++)
                txbuf[2 + j] =
                    ((std::uint64_t(tx_time) >> (8 * j)) & 255) << 4;

            if (count % 2 == 0 && !stop_requested()) {
                int tf = SOAPY_SDR_HAS_TIME;
                int sent = SoapySDRDevice_writeStream(
                    sdr, tx, tb, nt, &tf, tx_time, 400000);
                if (stop_requested()) break;
                if (sent < 0 || std::size_t(sent) != nt)
                    throw std::runtime_error("TX error: " + std::to_string(sent));
            }

            ++count;
            if (config.tx) continue;

            bool was_recording = bool(capture.file);
            capture.append(rxbuf.data(), std::size_t(n));

            bool reset = gap || !(options == active_options);
            if (reset) receiver = Receiver{};
            active_options = options;

            Frame frame = receiver.process(rxbuf.data(), std::size_t(n), options);
            std::lock_guard<std::mutex> lock(shared.mutex);

            if (was_recording && !capture.file) {
                shared.record = false;
                shared.data.recording = false;
                shared.data.record_error = capture.error;
            }
            shared.data.recorded_samples = capture.samples;

            if (reset || !frame.symbols.empty() || shared.data.frame.symbols.empty()) {
                shared.data.frame = std::move(frame);
                shared.data.frame_buffer = count;
                shared.data.options = active_options;
            }

            shared.data.buffers = count;
            shared.data.samples = n;
            shared.data.time = time;
            shared.data.diff = diff;
            shared.data.status = capture.file ? "Receiving and recording" : "Receiving";
        }
    } catch (const std::exception &error) {
        set_error(shared, error.what());
    }

    if (tx_on) SoapySDRDevice_deactivateStream(sdr, tx, 0, 0);
    if (rx_on) SoapySDRDevice_deactivateStream(sdr, rx, 0, 0);
    if (tx) SoapySDRDevice_closeStream(sdr, tx);
    if (rx) SoapySDRDevice_closeStream(sdr, rx);
    capture.stop();
    if (sdr) SoapySDRDevice_unmake(sdr);

    std::lock_guard<std::mutex> lock(shared.mutex);
    shared.data.recording = false;
    shared.data.record_error = capture.error;
    shared.data.finished = true;
    if (!shared.data.failed) shared.data.status = "Stopped";
}
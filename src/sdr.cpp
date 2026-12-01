#include "app.h"
#include <SoapySDR/Device.h>
#include <SoapySDR/Errors.h>
#include <SoapySDR/Formats.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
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

void run_sdr(const Config &config, Shared &shared) {
    SoapySDRDevice *sdr = nullptr;
    SoapySDRStream *rx = nullptr, *tx = nullptr;
    FILE *file = nullptr;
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
        check(SoapySDRDevice_setGain(sdr, SOAPY_SDR_RX, 0, 45), "RX gain");
        check(SoapySDRDevice_setGain(sdr, SOAPY_SDR_TX, 0, 45), "TX gain");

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
        std::string filename = std::string(config.tx ? "txdata_" : "rxdata_") +
                               (config.qpsk ? "qpsk.pcm" : "bpsk.pcm");
        file = std::fopen(filename.c_str(), "wb");
        if (!file) throw std::runtime_error("Cannot open " + filename);

        check(SoapySDRDevice_activateStream(sdr, rx, 0, 0, 0), "Start RX");
        rx_on = true;
        check(SoapySDRDevice_activateStream(sdr, tx, 0, 0, 0), "Start TX");
        tx_on = true;

        void *rb[] = {rxbuf.data()};
        const void *tb[] = {txbuf.data()};
        Filter filter;
        std::uint64_t count = 0;
        long long last = 0;
        int previous_samples = 0;
        bool have_time = false;

        std::printf("MTU RX: %zu, TX: %zu\nFile: %s\n", nr, nt, filename.c_str());

        while (!shared.stop) {
            int flags = 0;
            long long time = 0;
            int n = SoapySDRDevice_readStream(
                sdr, rx, rb, nr, &flags, &time, 400000);

            if (shared.stop) break;
            if (n == SOAPY_SDR_TIMEOUT || n == 0) continue;
            if (n < 0) throw std::runtime_error("RX error: " + std::to_string(n));
            if (!(flags & SOAPY_SDR_HAS_TIME))
                throw std::runtime_error("RX timestamp is missing");

            long long diff = time - last;
            if (have_time && std::llabs(diff -
                std::llround(previous_samples * 1e9 / SAMPLE_RATE)) > 250)
                filter = Filter{};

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

            if (count % 2 == 0 && !shared.stop) {
                int tf = SOAPY_SDR_HAS_TIME;
                int sent = SoapySDRDevice_writeStream(
                    sdr, tx, tb, nt, &tf, tx_time, 400000);
                if (shared.stop) break;
                if (sent < 0 || std::size_t(sent) != nt)
                    throw std::runtime_error("TX error: " + std::to_string(sent));
            }

            std::size_t samples = 2 * std::size_t(n);
            if (std::fwrite(rxbuf.data(), sizeof(std::int16_t), samples, file) != samples)
                throw std::runtime_error("PCM write error");

            Frame frame = matched_filter(filter, rxbuf.data(), n);
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.data.frame = std::move(frame);
            shared.data.buffers = ++count;
            shared.data.samples = n;
            shared.data.time = time;
            shared.data.diff = diff;
            shared.data.status = "Receiving and recording";
        }
    } catch (const std::exception &error) {
        set_error(shared, error.what());
    }

    if (tx_on) SoapySDRDevice_deactivateStream(sdr, tx, 0, 0);
    if (rx_on) SoapySDRDevice_deactivateStream(sdr, rx, 0, 0);
    if (tx) SoapySDRDevice_closeStream(sdr, tx);
    if (rx) SoapySDRDevice_closeStream(sdr, rx);
    if (file && std::fclose(file)) set_error(shared, "PCM close error");
    if (sdr) SoapySDRDevice_unmake(sdr);

    std::lock_guard<std::mutex> lock(shared.mutex);
    shared.data.finished = true;
    if (!shared.data.failed) shared.data.status = "Stopped";
}

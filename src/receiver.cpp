#include "app.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr double tau = 6.283185307179586;
constexpr double max_cfo = 100000;

IQ remove_modulation(IQ z, bool qpsk) {
    IQ square = z * z;
    return qpsk ? -square * square : square;
}

void fft(std::vector<IQ> &x) {
    const std::size_t n = x.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n / 2;
        for (; j & bit; bit /= 2) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }

    for (std::size_t len = 2; len <= n; len *= 2) {
        IQ step = std::polar(1.0f, float(-tau / len));
        for (std::size_t i = 0; i < n; i += len) {
            IQ w(1, 0);
            for (std::size_t k = 0; k < len / 2; ++k) {
                IQ a = x[i + k], b = x[i + k + len / 2] * w;
                x[i + k] = a + b;
                x[i + k + len / 2] = a - b;
                w *= step;
            }
        }
    }
}

bool estimate_frequency(const std::vector<IQ> &x, IQ dc, bool qpsk,
                        float peak, double &hz) {
    const std::size_t used = std::min<std::size_t>(8192, x.size());
    if (used < 96 || peak < 1e-10f) return false;

    std::size_t n = 1;
    while (n < used) n *= 2;

    std::vector<IQ> spectrum(n);
    double weight = 0;

    for (std::size_t i = 0; i < used; ++i) {
        IQ z = x[i] - dc;
        float p = std::norm(z);
        if (p < peak * 0.08f) continue;

        IQ powered = remove_modulation(z, qpsk);
        spectrum[i] = qpsk ? powered / p : powered;
        weight += p;
    }
    if (weight < 16 * double(peak)) return false;

    fft(spectrum);

    const int order = qpsk ? 4 : 2;
    const int size = int(n);
    auto power = [&](int k) {
        return std::norm(spectrum[(k + size) % size]);
    };

    const int limit = int(max_cfo * order * size / SAMPLE_RATE);
    int bin = 0;

    for (int k = -limit; k <= limit; ++k)
        if (power(k) > power(bin)) bin = k;

    if (power(bin) < 0.075 * weight * weight) return false;

    const double a = std::log(double(power(bin - 1)) + 1e-30);
    const double b = std::log(double(power(bin)) + 1e-30);
    const double c = std::log(double(power(bin + 1)) + 1e-30);
    const double d = a - 2 * b + c;
    const double frac = d < 0 ? std::clamp(0.5 * (a - c) / d, -0.5, 0.5) : 0;

    hz = (bin + frac) * SAMPLE_RATE / (size * order);
    return true;
}

double starting_phase(const std::array<double, SPS> &power) {
    int k = int(std::max_element(power.begin(), power.end()) - power.begin());
    const double a = power[(k + SPS - 1) % SPS], b = power[k];
    const double c = power[(k + 1) % SPS], d = a - 2 * b + c;
    return k + (d < 0 ? std::clamp(0.5 * (a - c) / d, -0.5, 0.5) : 0);
}
}

IQ Filter::push(IQ sample) {
    sum += sample - memory[cursor];
    memory[cursor] = sample;
    cursor = (cursor + 1) % SPS;
    return sum / float(SPS);
}

IQ Receiver::interpolate(double index) const {
    auto lo = std::uint64_t(index);
    float frac = float(index - lo);
    IQ a = history[lo % history_size];
    if (frac == 0) return a;
    return a + frac * (history[(lo + 1) % history_size] - a);
}

Frame Receiver::process(const std::int16_t *buf, std::size_t n,
                        const RxOptions &options) {
    Frame frame;
    if (!n) return frame;

    frame.raw.resize(n);
    frame.filtered.resize(n);
    frame.symbols.reserve(n / SPS + 2);

    IQ dc{};
    for (std::size_t i = 0; i < n; ++i) {
        frame.raw[i] = IQ(buf[2 * i], buf[2 * i + 1]) / 32768.0f;
        dc += frame.raw[i];
    }
    dc /= float(n);

    float peak = 0;
    for (IQ z : frame.raw) peak = std::max(peak, std::norm(z - dc));

    double hz = 0;
    const bool qpsk = options.qpsk;
    if (estimate_frequency(frame.raw, dc, qpsk, peak, hz)) {
        coarse_hz = carrier_found ? 0.9 * coarse_hz + 0.1 * hz : hz;
        signal_power = carrier_found ? 0.85f * signal_power + 0.15f * peak : peak;
        carrier_found = true;
    }

    const double step = options.frequency ? tau * coarse_hz / SAMPLE_RATE : 0;
    const auto rotation = std::polar(1.0, -step);
    auto oscillator = std::polar(1.0, -coarse_phase);

    for (std::size_t i = 0; i < n; ++i) {
        frame.filtered[i] = filter.push((frame.raw[i] - dc) * IQ(oscillator));
        oscillator *= rotation;
    }
    coarse_phase = std::remainder(coarse_phase + step * n, tau);

    const float threshold = std::max(1e-10f, 0.14f * signal_power);
    for (std::size_t i = 0; i < n; ++i) {
        auto index = total + i;
        history[index % history_size] = frame.filtered[i];
        envelope += 0.4f * (std::norm(frame.raw[i] - dc) - envelope);
        quiet = envelope >= threshold ? 0 : std::min(2 * SPS, quiet + 1);

        if (!carrier_found || quiet == 2 * SPS || index < SPS - 1) {
            if (acquisition_samples) {
                phase_power.fill(0);
                acquisition_samples = 0;
            }
            next = previous = -1;
            phase = fine = 0;
            phase_ready = false;
            continue;
        }

        if (next < 0) {
            const auto slot = index % SPS;
            double best = std::clamp(options.phase, 0, SPS - 1);
            if (options.timing) {
                phase_power[slot] += std::norm(frame.filtered[i]);
                if (++acquisition_samples < 12 * SPS) continue;
                best = starting_phase(phase_power);
            }
            next = double(index) + std::fmod(best - double(slot) + 2 * SPS, SPS);
        }
        if (next > double(index)) continue;

        const double position = next;
        const IQ sample = interpolate(position);
        const float p = std::norm(sample);
        double error = 0;

        if (options.timing && previous >= 0) {
            IQ old = interpolate(previous);
            IQ middle = interpolate((previous + position) * 0.5);
            double power = 0.5 * (std::norm(old) + p);
            if (power >= threshold)
                error = std::clamp(double((middle * std::conj(old - sample)).real()) /
                                   power, -1.0, 1.0);
        }
        previous = position;

        if (p >= threshold) {
            IQ z = sample;
            if (options.frequency) {
                if (!phase_ready) {
                    phase = std::arg(remove_modulation(sample, qpsk)) / (qpsk ? 4 : 2);
                    phase_ready = true;
                }

                z *= std::polar(1.0f, float(-phase));
                float a = z.real(), b = z.imag();
                double e = std::copysign(1.0f, a) * b;
                if (qpsk) e -= std::copysign(1.0f, b) * a;

                e /= std::abs(a) + std::abs(b) + 1e-10f;
                fine = std::clamp(fine + 0.007 * e, -0.30, 0.30);
                phase = std::remainder(phase + fine + 0.16 * e, tau);
                frame.fine_hz = fine * SAMPLE_RATE / (tau * period);
            }
            frame.symbols.push_back({position - double(total), sample, z});
        } else {
            phase = std::remainder(phase + fine, tau);
        }

        period = std::clamp(period + 0.004 * error, SPS - 0.3, SPS + 0.3);
        next += period + 0.30 * error;
    }

    total += n;
    frame.carrier_found = carrier_found;
    frame.coarse_hz = options.frequency ? coarse_hz : 0;
    frame.sps = period;
    return frame;
}
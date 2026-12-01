#include <SoapySDR/Device.h>
#include <SoapySDR/Formats.h>
#include <SoapySDR/Errors.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <vector>

const int SPS = 10;        // отсчётов на символ
const int HDR = 6;         // комплексных отсчётов под заголовок
const int AMP = 1500 << 4; // амплитуда

const int freq1 = 810000000;
const int freq2 = 820000000;

volatile sig_atomic_t running = 1;

// Обработка Ctrl+C и команды kill
void stop_program(int) {
    running = 0;
}

struct cplx {
    float re;
    float im;
};

// Генерация случайных битов
void gen_bits(uint8_t *bits, int n) {
    srand(12345);

    for (int i = 0; i < n; i++) {
        bits[i] = rand() % 2;
    }
}

// Сохранение битов
bool save_bits(const char *name, uint8_t *bits, int n) {
    FILE *f = fopen(name, "w");

    if (f == NULL) {
        perror(name);
        return false;
    }

    for (int i = 0; i < n; i++) {
        if (fprintf(f, "%d", bits[i]) < 0) {
            perror(name);
            fclose(f);
            return false;
        }
    }

    if (fclose(f) != 0) {
        perror(name);
        return false;
    }

    return true;
}

// Бит 1 -> +1, бит 0 -> -1
float bit2val(uint8_t bit) {
    return bit == 1 ? 1.0f : -1.0f;
}

// BPSK: один бит на символ
void bpsk(uint8_t *bits, int nsym, cplx *sym) {
    for (int k = 0; k < nsym; k++) {
        sym[k].re = bit2val(bits[k]);
        sym[k].im = 0;
    }
}

// QPSK: два бита на символ
void qpsk(uint8_t *bits, int nsym, cplx *sym) {
    for (int k = 0; k < nsym; k++) {
        sym[k].re = bit2val(bits[2 * k]);
        sym[k].im = bit2val(bits[2 * k + 1]);
    }
}

// Между символами вставляем SPS-1 нулей
void upsample(cplx *sym, int nsym, cplx *up) {
    for (int i = 0; i < nsym * SPS; i++) {
        up[i].re = 0;
        up[i].im = 0;
    }

    for (int k = 0; k < nsym; k++) {
        up[k * SPS] = sym[k];
    }
}

// Свёртка
void convolve(cplx *x, int n, float *h, int m, cplx *y) {
    for (int i = 0; i < n; i++) {
        y[i].re = 0;
        y[i].im = 0;

        for (int j = 0; j < m && j <= i; j++) {
            y[i].re += x[i - j].re * h[j];
            y[i].im += x[i - j].im * h[j];
        }
    }
}

// Записываем I/Q после заголовка
void to_buf(cplx *y, int n, int16_t *buf) {
    for (int i = 0; i < n; i++) {
        buf[2 * (HDR + i)] = (int16_t)(y[i].re * AMP);
        buf[2 * (HDR + i) + 1] = (int16_t)(y[i].im * AMP);
    }
}

// Вывод ошибки настройки SoapySDR
bool failed(int status, const char *step) {
    if (status == 0) {
        return false;
    }

    fprintf(
        stderr,
        "%s: код %d, %s\n",
        step, status, SoapySDRDevice_lastError()
    );

    return true;
}

// Подключение Pluto
SoapySDRDevice *make_device(const char *uri) {
    SoapySDRKwargs args = {};

    SoapySDRKwargs_set(&args, "driver", "plutosdr");
    SoapySDRKwargs_set(&args, "uri", uri);
    SoapySDRKwargs_set(&args, "direct", "1");
    SoapySDRKwargs_set(&args, "timestamp_every", "1920");
    SoapySDRKwargs_set(&args, "loopback", "0");

    SoapySDRDevice *sdr = SoapySDRDevice_make(&args);

    if (sdr == NULL) {
        fprintf(
            stderr,
            "Не удалось открыть %s: %s\n",
            uri, SoapySDRDevice_lastError()
        );
    }

    SoapySDRKwargs_clear(&args);
    return sdr;
}

int run(const char *uri, bool is_tx, int use_qpsk) {
    SoapySDRDevice *sdr = make_device(uri);

    if (sdr == NULL) {
        return 1;
    }

    SoapySDRStream *rxStream = NULL;
    SoapySDRStream *txStream = NULL;

    bool rx_started = false;
    bool tx_started = false;

    FILE *file = NULL;
    int result = 1;

    const int sample_rate = 2000000;
    const int rx_freq = is_tx ? freq2 : freq1;
    const int tx_freq = is_tx ? freq1 : freq2;

    const char *filename;
    const char *bits_filename;

    if (use_qpsk) {
        filename = is_tx ? "txdata_qpsk.pcm" : "rxdata_qpsk.pcm";
        bits_filename = "bits_qpsk.txt";
    } else {
        filename = is_tx ? "txdata_bpsk.pcm" : "rxdata_bpsk.pcm";
        bits_filename = "bits_bpsk.txt";
    }

    // При любой ошибке выходим из этого блока к освобождению устройства
    do {
        if (failed(
                SoapySDRDevice_setSampleRate(
                    sdr, SOAPY_SDR_RX, 0, sample_rate
                ),
                "Настройка частоты дискретизации RX"
            )) {
            break;
        }

        if (failed(
                SoapySDRDevice_setSampleRate(
                    sdr, SOAPY_SDR_TX, 0, sample_rate
                ),
                "Настройка частоты дискретизации TX"
            )) {
            break;
        }

        if (failed(
                SoapySDRDevice_setFrequency(
                    sdr, SOAPY_SDR_RX, 0, rx_freq, NULL
                ),
                "Настройка частоты RX"
            )) {
            break;
        }

        if (failed(
                SoapySDRDevice_setFrequency(
                    sdr, SOAPY_SDR_TX, 0, tx_freq, NULL
                ),
                "Настройка частоты TX"
            )) {
            break;
        }

        if (failed(
                SoapySDRDevice_setGain(
                    sdr, SOAPY_SDR_RX, 0, 45.0
                ),
                "Настройка усиления RX"
            )) {
            break;
        }

        if (failed(
                SoapySDRDevice_setGain(
                    sdr, SOAPY_SDR_TX, 0, 45.0
                ),
                "Настройка усиления TX"
            )) {
            break;
        }

        size_t channels[] = {0};

        rxStream = SoapySDRDevice_setupStream(
            sdr, SOAPY_SDR_RX, SOAPY_SDR_CS16,
            channels, 1, NULL
        );

        if (rxStream == NULL) {
            fprintf(
                stderr, "Создание RX: %s\n",
                SoapySDRDevice_lastError()
            );
            break;
        }

        txStream = SoapySDRDevice_setupStream(
            sdr, SOAPY_SDR_TX, SOAPY_SDR_CS16,
            channels, 1, NULL
        );

        if (txStream == NULL) {
            fprintf(
                stderr, "Создание TX: %s\n",
                SoapySDRDevice_lastError()
            );
            break;
        }

        size_t rx_mtu = SoapySDRDevice_getStreamMTU(sdr, rxStream);

        if (SoapySDRDevice_lastStatus() != 0 || rx_mtu == 0) {
            fprintf(
                stderr, "Ошибка получения MTU RX: %s\n",
                SoapySDRDevice_lastError()
            );
            break;
        }

        size_t tx_mtu = SoapySDRDevice_getStreamMTU(sdr, txStream);

        if (SoapySDRDevice_lastStatus() != 0 ||
            tx_mtu < (size_t)(HDR + SPS)) {
            fprintf(
                stderr, "Неверный MTU TX: %zu, %s\n",
                tx_mtu, SoapySDRDevice_lastError()
            );
            break;
        }

        printf("MTU RX: %zu, TX: %zu\n", rx_mtu, tx_mtu);

        // Буферы хранятся в динамической памяти
        std::vector<int16_t> rx_buffer(2 * rx_mtu);
        std::vector<int16_t> tx_buff(2 * tx_mtu, 0);

        int nsym = (tx_mtu - HDR) / SPS;
        int nb = use_qpsk ? nsym * 2 : nsym;
        int n = nsym * SPS;

        std::vector<uint8_t> bits(nb);
        std::vector<cplx> sym(nsym);
        std::vector<cplx> up(n);
        std::vector<cplx> y(n);

        float h[SPS];

        for (int i = 0; i < SPS; i++) {
            h[i] = 1;
        }

        // Генерируем биты
        gen_bits(bits.data(), nb);

        if (!save_bits(bits_filename, bits.data(), nb)) {
            break;
        }

        // Модуляция
        if (use_qpsk) {
            qpsk(bits.data(), nsym, sym.data());
        } else {
            bpsk(bits.data(), nsym, sym.data());
        }

        // Формирование прямоугольных импульсов
        upsample(sym.data(), nsym, up.data());
        convolve(up.data(), n, h, SPS, y.data());
        to_buf(y.data(), n, tx_buff.data());

        file = fopen(filename, "wb");

        if (file == NULL) {
            perror(filename);
            break;
        }

        if (failed(
                SoapySDRDevice_activateStream(
                    sdr, rxStream, 0, 0, 0
                ),
                "Запуск RX"
            )) {
            break;
        }

        rx_started = true;

        if (failed(
                SoapySDRDevice_activateStream(
                    sdr, txStream, 0, 0, 0
                ),
                "Запуск TX"
            )) {
            break;
        }

        tx_started = true;

        const long timeoutUs = 400000;
        long long last_time = 0;
        size_t buffers_read = 0;

        void *rx_buffs[] = {rx_buffer.data()};
        const void *tx_buffs[] = {tx_buff.data()};

        printf(
            "Режим: %s, модуляция: %s\n"
            "Файл: %s\n"
            "Для остановки нажми Ctrl+C\n",
            is_tx ? "tx" : "rx",
            use_qpsk ? "QPSK" : "BPSK",
            filename
        );

        while (running) {
            int flags = 0;
            long long timeNs = 0;

            int sr = SoapySDRDevice_readStream(
                sdr, rxStream, rx_buffs, rx_mtu,
                &flags, &timeNs, timeoutUs
            );

            if (!running) {
                break;
            }

            if (sr == SOAPY_SDR_TIMEOUT || sr == 0) {
                continue;
            }

            if (sr < 0) {
                fprintf(stderr, "Ошибка чтения RX: %d\n", sr);
                break;
            }

            // Для передачи по времени нужна метка принятого блока
            if (!(flags & SOAPY_SDR_HAS_TIME)) {
                fprintf(
                    stderr,
                    "RX не вернул временную метку.\n"
                    "Проверь прошивку и поддержку timestamping.\n"
                );
                break;
            }

            printf(
                "Buffer: %zu - Samples: %d, Flags: %d, "
                "Time: %lld, TimeDiff: %lld\n",
                buffers_read, sr, flags,
                timeNs, timeNs - last_time
            );

            last_time = timeNs;

            // Передача через 4 мс относительно принятой метки
            long long tx_time = timeNs + 4000000LL;

            // Маркеры заголовка
            tx_buff[0] = -1;
            tx_buff[1] = -1;
            tx_buff[10] = -1;
            tx_buff[11] = -1;

            // Восемь байт временной метки
            for (int i = 0; i < 8; i++) {
                uint8_t byte =
                    ((uint64_t)tx_time >> (8 * i)) & 0xff;

                tx_buff[2 + i] = (int16_t)(byte << 4);
            }

            // Передаём каждый второй блок
            if (buffers_read % 2 == 0 && running) {
                int tx_flags = SOAPY_SDR_HAS_TIME;

                int st = SoapySDRDevice_writeStream(
                    sdr, txStream, tx_buffs, tx_mtu,
                    &tx_flags, tx_time, timeoutUs
                );

                if (!running) {
                    break;
                }

                if (st < 0 || (size_t)st != tx_mtu) {
                    fprintf(
                        stderr,
                        "Ошибка TX: отправлено %d, ожидалось %zu\n",
                        st, tx_mtu
                    );
                    break;
                }
            }

            // Сохраняем только реально принятые I/Q
            size_t count = 2 * (size_t)sr;

            if (fwrite(
                    rx_buffer.data(),
                    sizeof(int16_t), count, file
                ) != count) {
                perror("Запись PCM");
                break;
            }

            buffers_read++;
        }

        if (!running) {
            result = 0;
        }

    } while (false);

    // Освобождаем устройство после ошибки или Ctrl+C
    if (tx_started) {
        SoapySDRDevice_deactivateStream(sdr, txStream, 0, 0);
    }

    if (rx_started) {
        SoapySDRDevice_deactivateStream(sdr, rxStream, 0, 0);
    }

    if (txStream != NULL) {
        SoapySDRDevice_closeStream(sdr, txStream);
    }

    if (rxStream != NULL) {
        SoapySDRDevice_closeStream(sdr, rxStream);
    }

    if (file != NULL) {
        if (fclose(file) != 0) {
            perror("Закрытие PCM");
            result = 1;
        }
    }

    SoapySDRDevice_unmake(sdr);
    printf("Устройство освобождено.\n");

    return result;
}

int main(int argc, char *argv[]) {
    if (argc < 2 || argc > 4) {
        printf(
            "Запуск: %s rx|tx [uri] [bpsk|qpsk]\n",
            argv[0]
        );
        return 1;
    }

    if (strcmp(argv[1], "rx") != 0 &&
        strcmp(argv[1], "tx") != 0) {
        printf("Первый аргумент должен быть rx или tx\n");
        return 1;
    }

    const char *uri = "usb:3.12.5";

    if (argc > 2) {
        uri = argv[2];
    }

    int use_qpsk = 0;

    if (argc > 3) {
        if (strcmp(argv[3], "qpsk") == 0) {
            use_qpsk = 1;
        } else if (strcmp(argv[3], "bpsk") != 0) {
            printf("Модуляция должна быть bpsk или qpsk\n");
            return 1;
        }
    }

    signal(SIGINT, stop_program);
    signal(SIGTERM, stop_program);

    bool is_tx = strcmp(argv[1], "tx") == 0;

    return run(uri, is_tx, use_qpsk);
}
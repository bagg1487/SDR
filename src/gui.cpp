#include "app.h"
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <thread>

static const ImVec4 CYAN(0.25f, 0.85f, 0.85f, 1.0f);
static const ImVec4 PURPLE(0.69f, 0.55f, 0.98f, 1.0f);
static const ImVec4 RED(1.0f, 0.40f, 0.45f, 1.0f);

static void apply_theme() {
    ImGui::StyleColorsDark();
    ImGuiStyle &s = ImGui::GetStyle();

    s.WindowPadding = ImVec2(18, 18);
    s.FramePadding = ImVec2(10, 7);
    s.ItemSpacing = ImVec2(12, 6);
    s.ItemInnerSpacing = ImVec2(8, 6);
    s.WindowRounding = 0;
    s.ChildRounding = 12;
    s.FrameRounding = 7;
    s.GrabRounding = 7;
    s.ScrollbarRounding = 7;
    s.WindowBorderSize = 0;
    s.ChildBorderSize = 1;

    auto *c = s.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.065f, 0.090f, 1);
    c[ImGuiCol_ChildBg] = ImVec4(0.080f, 0.095f, 0.125f, 1);
    c[ImGuiCol_Text] = ImVec4(0.90f, 0.93f, 0.97f, 1);
    c[ImGuiCol_TextDisabled] = ImVec4(0.48f, 0.55f, 0.65f, 1);
    c[ImGuiCol_Border] = ImVec4(0.15f, 0.19f, 0.25f, 1);
    c[ImGuiCol_Separator] = c[ImGuiCol_Border];
    c[ImGuiCol_FrameBg] = ImVec4(0.12f, 0.15f, 0.20f, 1);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.16f, 0.21f, 0.27f, 1);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.17f, 0.26f, 0.31f, 1);
    c[ImGuiCol_CheckMark] = CYAN;
    c[ImGuiCol_SliderGrab] = CYAN;
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.45f, 1.0f, 0.92f, 1);
    c[ImGuiCol_Button] = ImVec4(0.10f, 0.30f, 0.34f, 1);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.12f, 0.42f, 0.45f, 1);
    c[ImGuiCol_ButtonActive] = ImVec4(0.10f, 0.50f, 0.52f, 1);
    c[ImGuiCol_ScrollbarBg] = c[ImGuiCol_WindowBg];
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.20f, 0.25f, 0.31f, 1);

    ImGuiIO &io = ImGui::GetIO();
    const char *path = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
    FILE *font = std::fopen(path, "rb");

    if (font) {
        std::fclose(font);
        io.Fonts->AddFontFromFileTTF(
            path, 17.0f, nullptr, io.Fonts->GetGlyphRangesCyrillic());
    } else {
        io.Fonts->AddFontDefault();
    }
}

static void metric(const char *label, const char *value, ImVec4 color) {
    ImGui::BeginChild(label, ImVec2(0, 76), true);
    ImGui::TextDisabled("%s", label);
    ImGui::TextColored(color, "%s", value);
    ImGui::EndChild();
}

static void waveform(const char *title, const std::vector<IQ> &samples,
                     std::size_t start, int limit, float height,
                     const std::vector<Symbol> *marks = nullptr) {
    ImGui::BeginChild(title, ImVec2(0, height), true,
                      ImGuiWindowFlags_NoScrollbar);
    ImGui::TextUnformatted(title);
    ImGui::SameLine();
    ImGui::TextColored(CYAN, "I");
    ImGui::SameLine();
    ImGui::TextColored(PURPLE, "Q");

    std::size_t n = std::min(samples.size() - std::min(start, samples.size()),
                             std::size_t(limit));
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 size(std::max(20.0f, ImGui::GetContentRegionAvail().x),
                std::max(35.0f, height - 80.0f));
    ImGui::InvisibleButton("canvas", size);

    ImDrawList *draw = ImGui::GetWindowDrawList();
    ImVec2 end(p.x + size.x, p.y + size.y);
    draw->AddRectFilled(p, end, IM_COL32(13, 18, 26, 255), 6);

    for (int k = 1; k < 5; k++) {
        float x = p.x + size.x * k / 5;
        float y = p.y + size.y * k / 5;
        draw->AddLine(ImVec2(x, p.y), ImVec2(x, end.y),
                      IM_COL32(34, 43, 58, 255));
        draw->AddLine(ImVec2(p.x, y), ImVec2(end.x, y),
                      IM_COL32(34, 43, 58, 255));
    }

    float extent = 0.0001f;
    for (std::size_t k = 0; k < n; k++)
        extent = std::max(extent, 1.15f * std::max(
            std::abs(samples[start + k].real()),
            std::abs(samples[start + k].imag())));

    draw->AddLine(ImVec2(p.x, p.y + size.y / 2),
                  ImVec2(end.x, p.y + size.y / 2),
                  IM_COL32(65, 77, 95, 255));

    if (n > 1) {
        draw->PushClipRect(p, end, true);
        for (int c = 0; c < 2; c++) {
            draw->PathClear();
            for (std::size_t k = 0; k < n; k++) {
                float value = c ? samples[start + k].imag() : samples[start + k].real();
                draw->PathLineTo(ImVec2(
                    p.x + size.x * k / float(n - 1),
                    p.y + size.y / 2 - value * size.y / (2 * extent)));
            }
            draw->PathStroke(
                ImGui::ColorConvertFloat4ToU32(c ? PURPLE : CYAN), 0, 1.6f);
        }

        if (marks) {
            for (const Symbol &symbol : *marks) {
                double offset = symbol.position - start;
                if (offset < 0 || offset > double(n - 1)) continue;

                float x = p.x + size.x * float(offset / (n - 1));
                for (int c = 0; c < 2; ++c) {
                    float value = c ? symbol.filtered.imag() : symbol.filtered.real();
                    draw->AddCircleFilled(
                        ImVec2(x, p.y + size.y / 2 -
                                   value * size.y / (2 * extent)),
                        3.0f, IM_COL32(255, 206, 110, 255));
                }
            }
        }
        draw->PopClipRect();
    } else {
        draw->AddText(ImVec2(p.x + 12, p.y + 12),
                      IM_COL32(130, 145, 165, 255), "Waiting for samples...");
    }

    ImGui::TextDisabled("%zu samples | range +/- %.3f", n, extent);
    ImGui::EndChild();
}

static void constellation(const std::vector<IQ> &symbols, float height,
                          bool corrected) {
    ImGui::BeginChild("scatter", ImVec2(0, height), true);
    ImGui::TextUnformatted("SYMBOL CONSTELLATION");
    ImGui::TextDisabled("%s", corrected ? "After carrier correction"
                                        : "Carrier correction disabled");

    float size = std::max(40.0f, std::min(
        ImGui::GetContentRegionAvail().x,
        ImGui::GetContentRegionAvail().y - 80));

    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 end(p.x + size, p.y + size);
    ImVec2 center(p.x + size / 2, p.y + size / 2);
    ImGui::InvisibleButton("canvas", ImVec2(size, size));

    ImDrawList *draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p, end, IM_COL32(13, 18, 26, 255), 8);

    for (int k = 1; k < 8; k++) {
        float x = p.x + size * k / 8;
        float y = p.y + size * k / 8;
        draw->AddLine(ImVec2(x, p.y), ImVec2(x, end.y),
                      IM_COL32(32, 41, 55, 255));
        draw->AddLine(ImVec2(p.x, y), ImVec2(end.x, y),
                      IM_COL32(32, 41, 55, 255));
    }

    draw->AddLine(ImVec2(p.x, center.y), ImVec2(end.x, center.y),
                  IM_COL32(90, 105, 125, 255));
    draw->AddLine(ImVec2(center.x, p.y), ImVec2(center.x, end.y),
                  IM_COL32(90, 105, 125, 255));

    float extent = 0.001f;
    for (IQ value : symbols)
        extent = std::max(extent, 1.1f * std::max(
            std::abs(value.real()), std::abs(value.imag())));

    float scale = size / (2 * extent);
    draw->PushClipRect(p, end, true);
    for (IQ value : symbols) {
        ImVec2 point(center.x + value.real() * scale,
                     center.y - value.imag() * scale);
        draw->AddCircleFilled(point, 4.0f, IM_COL32(65, 225, 210, 35));
        draw->AddCircleFilled(point, 2.0f, IM_COL32(85, 235, 220, 220));
    }
    draw->PopClipRect();

    ImGui::TextDisabled("I horizontal | Q vertical");
    ImGui::TextDisabled("Axis range: +/- %.3f", extent);
    ImGui::TextDisabled("%zu symbol samples", symbols.size());
    ImGui::EndChild();
}

int run_gui(const Config &config) {
    if (!glfwInit()) return 1;

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    GLFWwindow *window = glfwCreateWindow(
        1400, 900, "PlutoSDR | Signal Monitor", nullptr, nullptr);

    if (!window) {
        glfwTerminate();
        return 1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    apply_theme();

    if (!ImGui_ImplGlfw_InitForOpenGL(window, true)) {
        ImGui::DestroyContext();
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    if (!ImGui_ImplOpenGL3_Init("#version 130")) {
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    Shared shared;
    RxOptions options;
    options.qpsk = config.qpsk;
    shared.options = options;

    Snapshot data;
    std::thread worker(run_sdr, std::cref(config), std::ref(shared));
    bool normalize = true;
    bool gain_initialized = false;
    float gain_db = DEFAULT_RX_GAIN;
    int plot_limit = 1920;

    while (running && !shared.stop && !glfwWindowShouldClose(window)) {
        glfwPollEvents();

        bool record_enabled;
        {
            std::lock_guard<std::mutex> lock(shared.mutex);
            data = shared.data;
            record_enabled = shared.record;
        }

        int width, height;
        glfwGetFramebufferSize(window, &width, &height);
        if (!width || !height) {
            glfwWaitEventsTimeout(0.05);
            continue;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("Monitor", nullptr,
                     ImGuiWindowFlags_NoDecoration |
                     ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings);

        ImGui::TextColored(CYAN, "PLUTO / SIGNAL MONITOR");
        ImGui::SameLine();
        ImGui::TextDisabled("   RX  /  %s", options.qpsk ? "QPSK" : "BPSK");

        ImGui::BeginChild("controls", ImVec2(245, 0), true);
        ImGui::TextDisabled("DEVICE");
        ImGui::TextWrapped("%s", config.uri.c_str());
        ImGui::TextColored(
            data.failed ? RED : CYAN, "%s",
            data.failed ? "ERROR" :
            data.finished ? "STOPPED" :
            data.buffers ? "LIVE" : "CONNECTING");
        ImGui::TextWrapped("%s", data.status.c_str());

        ImGui::Separator();
        ImGui::TextDisabled("RADIO");
        ImGui::Text("RX     %.0f MHz", config.tx ? 820.0 : 810.0);
        ImGui::Text("TX     %.0f MHz", config.tx ? 810.0 : 820.0);
        ImGui::Text("Rate   %.3g MHz", SAMPLE_RATE / 1e6);
        ImGui::Text("SPS    %d", SPS);

        if (data.gain_available) {
            if (!gain_initialized) {
                gain_db = data.gain_applied;
                gain_initialized = true;
            }

            ImGui::SetNextItemWidth(-1);
            ImGui::SliderFloat("##gain", &gain_db, data.gain_min, data.gain_max,
                               "RX gain %.0f dB");
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.requested_gain = gain_db;
            }
            ImGui::TextDisabled("Applied: %.1f dB", data.gain_applied);
        }
        if (!data.gain_error.empty())
            ImGui::TextWrapped("RX gain: %s", data.gain_error.c_str());

        ImGui::Separator();
        ImGui::TextDisabled("RECORDING");
        if (ImGui::Checkbox("Record raw I/Q", &record_enabled)) {
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.record = record_enabled;
        }

        if (!data.record_path.empty()) {
            ImGui::TextWrapped("%s", data.record_path.c_str());
            ImGui::TextDisabled("%s | %.2f MiB", data.recording ? "REC" : "Stopped",
                                data.recorded_samples * (4.0 / (1024 * 1024)));
        }
        if (!data.record_error.empty())
            ImGui::TextWrapped("%s", data.record_error.c_str());

        ImGui::Separator();
        ImGui::TextDisabled("RECEIVER");
        int modulation = options.qpsk ? 1 : 0;
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##modulation", &modulation, "BPSK\0QPSK\0");

        RxOptions next_options = options;
        next_options.qpsk = modulation == 1;
        ImGui::Checkbox("Symbol sync", &next_options.timing);
        ImGui::BeginDisabled(next_options.timing);
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderInt("##phase", &next_options.phase, 0, SPS - 1, "Phase %d");
        ImGui::EndDisabled();
        ImGui::Checkbox("Frequency sync", &next_options.frequency);
        ImGui::Checkbox("Normalize constellation", &normalize);

        if (!(next_options == options)) {
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.options = options = next_options;
        }

        const bool applying = !(data.options == options);
        const Frame empty{};
        const Frame &frame = applying ? empty : data.frame;
        const auto &selected = frame.symbols;

        std::size_t start = 0;
        if (!selected.empty() && frame.filtered.size() > std::size_t(plot_limit)) {
            double first = std::max(0.0, std::floor(selected.front().position) - SPS);
            start = std::min(std::size_t(first), frame.filtered.size() - plot_limit);
        }

        std::vector<IQ> symbols;
        for (const Symbol &symbol : selected)
            if (symbol.position >= double(start) &&
                symbol.position <= double(start + plot_limit - 1))
                symbols.push_back(symbol.corrected);

        auto display_symbols = symbols;
        if (normalize && !display_symbols.empty()) {
            double power = 0;
            for (IQ value : display_symbols) power += std::norm(value);
            float rms = std::sqrt(power / display_symbols.size());
            if (rms > 1e-8f)
                for (IQ &value : display_symbols) value /= rms;
        }

        if (applying) {
            ImGui::TextDisabled("Applying receiver settings...");
        } else if (frame.carrier_found) {
            if (options.frequency) {
                ImGui::Text("Coarse CFO: %+.0f Hz", frame.coarse_hz);
                ImGui::Text("Fine CFO:   %+.0f Hz", frame.fine_hz);
            }
            ImGui::Text("Clock: %.4f samples/symbol", frame.sps);
        } else {
            ImGui::TextDisabled("Waiting for PSK signal");
        }

        if (!applying) {
            ImGui::Text("Plot block: %llu",
                        static_cast<unsigned long long>(data.frame_buffer));
            if (data.buffers > data.frame_buffer + 32)
                ImGui::TextDisabled("Showing last signal block");
        }
        ImGui::TextWrapped("Yellow markers show selected symbol samples.");

        ImGui::Separator();
        ImGui::TextDisabled("DISPLAY");
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderInt("##limit", &plot_limit, 100, 4096, "%d samples");

        ImGui::Dummy(ImVec2(0, 8));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.38f, 0.13f, 0.18f, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.55f, 0.18f, 0.24f, 1));
        if (ImGui::Button("Stop and close", ImVec2(-1, 38)))
            shared.stop = true;
        ImGui::PopStyleColor(2);
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::BeginChild("content", ImVec2(0, 0), false);

        char values[4][48];
        std::snprintf(values[0], sizeof(values[0]), "%llu",
                      static_cast<unsigned long long>(data.buffers));
        std::snprintf(values[1], sizeof(values[1]), "%zu", frame.raw.size());
        std::snprintf(values[2], sizeof(values[2]), "%zu", symbols.size());

        if (data.buffers > 1)
            std::snprintf(values[3], sizeof(values[3]), "%.3f ms", data.diff / 1e6);
        else
            std::snprintf(values[3], sizeof(values[3]), "--");

        if (ImGui::BeginTable("metrics", 4, ImGuiTableFlags_SizingStretchSame)) {
            const char *labels[] = {
                "RX BUFFERS", "BLOCK SAMPLES", "SYMBOLS", "TIME DIFF"
            };
            for (int k = 0; k < 4; k++) {
                ImGui::TableNextColumn();
                metric(labels[k], values[k], k == 2 ? PURPLE : CYAN);
            }
            ImGui::EndTable();
        }

        float available = ImGui::GetContentRegionAvail().y;
        float plot_height = std::max(150.0f, (available - 24) / 3);

        if (ImGui::BeginTable("charts", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Waveforms", ImGuiTableColumnFlags_WidthStretch, 1.6f);
            ImGui::TableSetupColumn("Symbols", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableNextColumn();

            waveform("RECEIVED I/Q", frame.raw, start, plot_limit, plot_height);
            waveform("MATCHED FILTER", frame.filtered, start, plot_limit, plot_height,
                     &selected);
            waveform("SYMBOL SAMPLES", symbols, 0, plot_limit, plot_height);

            ImGui::TableNextColumn();
            constellation(display_symbols, std::max(150.0f, available), options.frequency);
            ImGui::EndTable();
        }

        ImGui::EndChild();
        ImGui::End();
        ImGui::Render();

        glViewport(0, 0, width, height);
        glClearColor(0.055f, 0.065f, 0.090f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    shared.stop = true;
    worker.join();
    bool failed = shared.data.failed;

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return failed ? 1 : 0;
}
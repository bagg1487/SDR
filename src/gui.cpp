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
    s.ItemSpacing = ImVec2(12, 12);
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
    c[ImGuiCol_ButtonActive] = ImVec4(0.10f, 0.50f, 0.50f, 1);
    c[ImGuiCol_ScrollbarBg] = c[ImGuiCol_WindowBg];
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.20f, 0.25f, 0.32f, 1);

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
                     int limit, float height, int phase = -1,
                     std::uint64_t first = 0, std::size_t valid = 0) {
    ImGui::BeginChild(title, ImVec2(0, height), true,
                      ImGuiWindowFlags_NoScrollbar);
    ImGui::TextUnformatted(title);
    ImGui::SameLine();
    ImGui::TextColored(CYAN, "I");
    ImGui::SameLine();
    ImGui::TextColored(PURPLE, "Q");

    std::size_t n = std::min(samples.size(), std::size_t(limit));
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

    float extent = 0.1f;
    for (std::size_t k = 0; k < n; k++)
        extent = std::max(extent, 1.15f * std::max(
            std::abs(samples[k].real()), std::abs(samples[k].imag())));

    draw->AddLine(ImVec2(p.x, p.y + size.y / 2),
                  ImVec2(end.x, p.y + size.y / 2),
                  IM_COL32(65, 77, 95, 255));

    if (n > 1) {
        draw->PushClipRect(p, end, true);
        for (int c = 0; c < 2; c++) {
            draw->PathClear();
            for (std::size_t k = 0; k < n; k++) {
                float value = c ? samples[k].imag() : samples[k].real();
                draw->PathLineTo(ImVec2(
                    p.x + size.x * k / float(n - 1),
                    p.y + size.y / 2 - value * size.y / (2 * extent)));
            }
            draw->PathStroke(
                ImGui::ColorConvertFloat4ToU32(c ? PURPLE : CYAN), 0, 1.6f);
        }

        if (phase >= 0) {
            for (std::size_t k = valid; k < n; k++) {
                if ((first + k) % SPS != std::uint64_t(phase)) continue;
                float x = p.x + size.x * k / float(n - 1);
                for (int c = 0; c < 2; c++) {
                    float value = c ? samples[k].imag() : samples[k].real();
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

static void constellation(const std::vector<IQ> &symbols, float height) {
    ImGui::BeginChild("scatter", ImVec2(0, height), true);
    ImGui::TextUnformatted("SYMBOL CONSTELLATION");
    ImGui::TextDisabled("After matched filter and sampling");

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

    float extent = 1.2f;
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
    Snapshot data;
    std::thread worker(run_sdr, std::cref(config), std::ref(shared));
    bool automatic = true, normalize = true;
    int phase = SPS - 1, plot_limit = 512;

    while (running && !shared.stop && !glfwWindowShouldClose(window)) {
        glfwPollEvents();
        {
            std::lock_guard<std::mutex> lock(shared.mutex);
            data = shared.data;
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
        ImGui::TextDisabled("   %s  /  %s",
                            config.tx ? "TX" : "RX",
                            config.qpsk ? "QPSK" : "BPSK");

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
        ImGui::Text("Rate   2 MHz");
        ImGui::Text("SPS    %d", SPS);

        ImGui::Separator();
        ImGui::TextDisabled("SYMBOL SAMPLING");
        ImGui::Checkbox("Auto phase", &automatic);
        ImGui::BeginDisabled(automatic);
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderInt("##phase", &phase, 0, SPS - 1, "Phase %d");
        ImGui::EndDisabled();
        ImGui::Checkbox("Normalize constellation", &normalize);

        auto symbols = select_symbols(data.frame, phase, automatic);
        auto display_symbols = symbols;

        if (normalize && !display_symbols.empty()) {
            double power = 0;
            for (IQ value : display_symbols) power += std::norm(value);
            float rms = std::sqrt(power / display_symbols.size());
            if (rms > 1e-8f)
                for (IQ &value : display_symbols) value /= rms;
        }

        ImGui::TextDisabled("Selected phase: %d", phase);
        ImGui::TextDisabled("Matched FIR: %d taps", SPS);
        ImGui::TextWrapped("Yellow markers show selected symbol samples.");

        ImGui::Separator();
        ImGui::TextDisabled("DISPLAY");
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderInt("##limit", &plot_limit, 100, 2000, "%d samples");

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
        std::snprintf(values[1], sizeof(values[1]), "%d", data.samples);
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

            waveform("RECEIVED I/Q", data.frame.raw, plot_limit, plot_height);
            waveform("MATCHED FILTER", data.frame.filtered, plot_limit,
                     plot_height, phase, data.frame.first, data.frame.valid);
            waveform("SYMBOL SAMPLES", symbols, plot_limit, plot_height);

            ImGui::TableNextColumn();
            constellation(display_symbols, std::max(150.0f, available));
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
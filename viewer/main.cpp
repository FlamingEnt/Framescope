// SPDX-License-Identifier: Apache-2.0
#include "core.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_opengl.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>
#include <implot.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {
constexpr std::uint16_t default_port = 4711;
constexpr double min_span_ms = 0.02;
constexpr double max_span_ms = 3600000.0;
constexpr float lane_height = 21.0f;
constexpr float time_axis_height = 26.0f;
constexpr float label_width = 148.0f;

struct Options {
    std::uint16_t port = default_port;
    bool smoke = false;
    bool smoke_capture = false;
    bool smoke_gpu_capture = false;
};

struct Selection {
    std::uint32_t thread;
    std::uint16_t site;
    std::uint64_t begin;
    std::uint64_t end;
    bool marker;
};
struct App {
    fs::Server server;
    int port_input = default_port;
    bool dark = true;
    bool follow = true;
    std::uint64_t serial = 0;
    double begin_ms = 0;
    double span_ms = 200.0;
    std::optional<Selection> selection;
};

struct GL {
    using Viewport = void (APIENTRY *)(GLint, GLint, GLsizei, GLsizei);
    using ClearColor = void (APIENTRY *)(GLfloat, GLfloat, GLfloat, GLfloat);
    using Clear = void (APIENTRY *)(GLbitfield);
    using Error = GLenum (APIENTRY *)();
    Viewport viewport = nullptr;
    ClearColor clear_color = nullptr;
    Clear clear = nullptr;
    Error error = nullptr;
    bool load() {
        viewport = reinterpret_cast<Viewport>(SDL_GL_GetProcAddress("glViewport"));
        clear_color = reinterpret_cast<ClearColor>(SDL_GL_GetProcAddress("glClearColor"));
        clear = reinterpret_cast<Clear>(SDL_GL_GetProcAddress("glClear"));
        error = reinterpret_cast<Error>(SDL_GL_GetProcAddress("glGetError"));
        return viewport && clear_color && clear && error;
    }
};

void usage(const char* binary) {
    std::printf("Usage: %s [--port PORT] [--smoke | --smoke-capture | --smoke-gpu-capture]\n"
                "  --port    Listen on IPv4 loopback (default 4711; 0 picks a free port).\n"
                "  --smoke   Start OpenGL and render three frames, then exit.\n"
                "  --smoke-capture   Exit after rendering connected demo data (test mode).\n"
                "  --smoke-gpu-capture   Exit after rendering GPU query results (test mode).\n", binary);
}

bool parse_port(std::string_view s, std::uint16_t& port) {
    unsigned value = 0;
    const auto result = std::from_chars(s.data(), s.data() + s.size(), value);
    if (s.empty() || result.ec != std::errc{} || result.ptr != s.data() + s.size() ||
        value > std::numeric_limits<std::uint16_t>::max()) {
        return false;
    }
    port = static_cast<std::uint16_t>(value);
    return true;
}

double to_ms(const fs::Session& session, std::uint64_t ticks) {
    return session.tick_hz ? 1000.0 * static_cast<double>(ticks) /
        static_cast<double>(session.tick_hz) : 0.0;
}
double time_ms(const fs::Session& session, std::uint64_t ticks) {
    return ticks >= session.origin ? to_ms(session, ticks - session.origin)
        : -to_ms(session, session.origin - ticks);
}
double duration_ms(const fs::Session& session, std::uint64_t a, std::uint64_t b) {
    return b >= a ? to_ms(session, b - a) : 0.0;
}
const fs::Site* lookup(const fs::Session& session, std::uint16_t site) {
    const auto it = session.sites.find(site);
    return it != session.sites.end() ? &it->second : nullptr;
}

void theme(bool dark) {
    if (dark) {
        ImGui::StyleColorsDark();
        ImPlot::StyleColorsDark();
    } else {
        ImGui::StyleColorsLight();
        ImPlot::StyleColorsLight();
    }
    auto& style = ImGui::GetStyle();
    style.WindowRounding = 6;
    style.ChildRounding = 5;
    style.FrameRounding = 5;
    style.GrabRounding = 4;
    style.TabRounding = 5;
    style.WindowPadding = ImVec2(11, 10);
    style.FramePadding = ImVec2(7, 4);
    style.ItemSpacing = ImVec2(8, 7);
    style.Colors[ImGuiCol_HeaderActive] = dark
        ? ImVec4(0.15f, 0.39f, 0.65f, 1) : ImVec4(0.18f, 0.47f, 0.81f, 1);
    style.Colors[ImGuiCol_CheckMark] = ImVec4(0.20f, 0.55f, 0.93f, 1);
}

void workspace() {
    const auto* vp = ImGui::GetMainViewport();
    const ImGuiID dock = ImHashStr("FrameScopeWorkspace");
    if (!ImGui::DockBuilderGetNode(dock)) {
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock, vp->WorkSize);
        ImGuiID center = dock;
        const ImGuiID side = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.28f, nullptr, &center);
        const ImGuiID graphs = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.35f, nullptr, &center);
        ImGuiID inspector = side;
        const ImGuiID controls = ImGui::DockBuilderSplitNode(side, ImGuiDir_Up, 0.45f, nullptr, &inspector);
        ImGui::DockBuilderDockWindow("Timeline", center);
        ImGui::DockBuilderDockWindow("Frames and counters", graphs);
        ImGui::DockBuilderDockWindow("Connection", controls);
        ImGui::DockBuilderDockWindow("Inspector", inspector);
        ImGui::DockBuilderFinish(dock);
    }
    ImGui::DockSpaceOverViewport(dock, vp);
}

void controls(App& app, const fs::Session& session) {
    if (ImGui::Begin("Connection")) {
        if (ImGui::Checkbox("Dark theme", &app.dark)) theme(app.dark);
        ImGui::Separator();
        if (app.server.listening()) {
            ImGui::Text("127.0.0.1:%u", static_cast<unsigned>(app.server.port()));
            ImGui::SameLine();
            if (ImGui::Button("Stop listening")) app.server.stop();
        } else {
            ImGui::SetNextItemWidth(100);
            ImGui::InputInt("Port", &app.port_input);
            app.port_input = std::clamp(app.port_input, 0, 65535);
            if (ImGui::Button("Listen on loopback"))
                app.server.listen(static_cast<std::uint16_t>(app.port_input));
        }
        const bool connected = app.server.connected();
        if (connected) {
            ImGui::TextColored(ImVec4(0.19f, 0.69f, 0.42f, 1), "Connected");
            ImGui::SameLine(); ImGui::TextUnformatted(session.name.c_str());
        } else {
            ImGui::TextUnformatted(app.server.listening() ? "Waiting for an instrumented process" : "Offline");
        }
        ImGui::BeginDisabled(!connected);
        if (app.server.capturing()) {
            if (ImGui::Button("Pause capture")) app.server.set_capture(false);
        } else {
            if (ImGui::Button("Start capture")) app.server.set_capture(true);
        }
        ImGui::EndDisabled();
        if (connected) {
            ImGui::SameLine();
            ImGui::TextUnformatted(app.server.capturing() ? "Recording requested" : "Paused requested");
        }
        if (!app.server.error().empty())
            ImGui::TextWrapped("%s", app.server.error().c_str());
        ImGui::Text("%zu threads", session.threads.size());
    }
    ImGui::End();
}

double major_step(double span, float pixels) {
    const double desired = span / std::max(2.0, static_cast<double>(pixels) / 104.0);
    const double decade = std::pow(10.0, std::floor(std::log10(desired)));
    const double normalized = desired / decade;
    return decade * (normalized <= 1 ? 1 : normalized <= 2 ? 2 : normalized <= 5 ? 5 : 10);
}

const char* short_name(const fs::Session& session, std::uint16_t id) {
    const auto* site = lookup(session, id);
    return site ? site->name.c_str() : "Unknown site";
}

ImU32 zone_color(std::uint16_t site, bool dark) {
    const float hue = static_cast<float>(static_cast<std::uint32_t>(site) * 277u % 997u) / 997.0f;
    float r, g, b;
    ImGui::ColorConvertHSVtoRGB(hue, dark ? 0.62f : 0.70f, dark ? 0.69f : 0.60f, r, g, b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, 1));
}

bool same(const Selection& lhs, const Selection& rhs) {
    return lhs.thread == rhs.thread && lhs.site == rhs.site && lhs.marker == rhs.marker &&
           lhs.begin == rhs.begin && lhs.end == rhs.end;
}

void timeline_content(App& app, const fs::Session& session) {
    const float width = ImGui::GetContentRegionAvail().x;
    const float plot_w = width - label_width;
    if (plot_w < 32.0f) {
        ImGui::TextUnformatted("Widen this panel to see the timeline.");
        return;
    }
    if (session.threads.empty()) {
        ImGui::TextUnformatted("Start the demo or an instrumented application to see its threads.");
        return;
    }
    const double latest = std::max(0.0, time_ms(session, session.latest));
    if (app.follow) app.begin_ms = std::max(0.0, latest - app.span_ms * 0.95);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float plot_x = origin.x + label_width;
    const bool hover = ImGui::IsWindowHovered() && mouse.x >= plot_x &&
        mouse.x <= plot_x + plot_w && mouse.y >= origin.y;
    if (hover) {
        const double wheel = static_cast<double>(ImGui::GetIO().MouseWheel);
        if (wheel != 0.0 && ImGui::GetIO().KeyShift)
            ImGui::SetScrollY(ImGui::GetScrollY() - static_cast<float>(wheel) * 48.f);
        if (wheel != 0.0 && !ImGui::GetIO().KeyShift) {
            const double frac = std::clamp(static_cast<double>(mouse.x - plot_x) / plot_w, 0.0, 1.0);
            const double anchor = app.begin_ms + frac * app.span_ms;
            app.span_ms = std::clamp(app.span_ms * std::pow(0.78, wheel), min_span_ms, max_span_ms);
            app.begin_ms = std::max(0.0, anchor - frac * app.span_ms);
            app.follow = false;
        }
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
            app.begin_ms = std::max(0.0, app.begin_ms -
                static_cast<double>(ImGui::GetIO().MouseDelta.x) / plot_w * app.span_ms);
            app.follow = false;
        }
    }
    const double end_ms = app.begin_ms + app.span_ms;
    const auto x_at = [&](double ms) {
        return plot_x + plot_w * static_cast<float>((ms - app.begin_ms) / app.span_ms);
    };

    std::map<std::uint32_t, unsigned> lane_counts;
    float total_height = time_axis_height;
    for (const auto& [id, lane] : session.threads) {
        unsigned depth = 0;
        for (const auto& zone : lane.zones) depth = std::max(depth, std::min(zone.depth, 63u));
        lane_counts.emplace(id, depth + 1u);
        total_height += 24.0f + static_cast<float>(depth + 1u) * lane_height;
    }
    ImGui::Dummy(ImVec2(width, total_height));

    auto* draw = ImGui::GetWindowDrawList();
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 muted = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 grid = ImGui::GetColorU32(ImGuiCol_Border);
    const ImU32 lane_fill = ImGui::GetColorU32(ImGuiCol_TableRowBgAlt);
    const ImU32 heading = ImGui::GetColorU32(ImGuiCol_TabDimmed);
    float y = origin.y + time_axis_height;
    bool alternate = false;
    for (const auto& [id, lane] : session.threads) {
        const float height = 24.0f + static_cast<float>(lane_counts.at(id)) * lane_height;
        if (alternate) draw->AddRectFilled(ImVec2(origin.x, y),
            ImVec2(origin.x + width, y + height), lane_fill);
        alternate = !alternate;
        draw->AddRectFilled(ImVec2(origin.x, y), ImVec2(origin.x + width, y + 21.0f), heading);
        draw->PushClipRect(ImVec2(origin.x, y), ImVec2(plot_x - 5, y + 22), true);
        const std::string alias = lane.name.empty() ? "Thread " + std::to_string(id) : lane.name;
        draw->AddText(ImVec2(origin.x + 6, y + 3), text, alias.c_str());
        draw->PopClipRect();
        y += height;
    }
    draw->PushClipRect(ImVec2(plot_x, origin.y), ImVec2(plot_x + plot_w, origin.y + total_height), true);
    const double step = major_step(app.span_ms, plot_w);
    double tick = std::ceil(app.begin_ms / step) * step;
    for (int n = 0; tick <= end_ms && n < 64; ++n, tick += step) {
        const float x = x_at(tick);
        draw->AddLine(ImVec2(x, origin.y + time_axis_height - 7),
            ImVec2(x, origin.y + total_height), grid);
        char time_label[32];
        std::snprintf(time_label, sizeof(time_label), "%.5g ms", tick);
        draw->AddText(ImVec2(x + 4, origin.y + 2), muted, time_label);
    }
    y = origin.y + time_axis_height;
    std::optional<Selection> hovered;
    for (const auto& [id, lane] : session.threads) {
        for (const auto& zone : lane.zones) {
            const double first = time_ms(session, zone.begin);
            const double last = time_ms(session, zone.end);
            if (last < app.begin_ms || first > end_ms) continue;
            const float left = std::max(plot_x, x_at(first));
            const float right = std::min(plot_x + plot_w, std::max(left + 2, x_at(last)));
            const float top = y + 22.0f + static_cast<float>(std::min(zone.depth, 63u)) * lane_height;
            const ImVec2 mn(left, top);
            const ImVec2 mx(right, top + lane_height - 3);
            const Selection item{id, zone.site, zone.begin, zone.end, false};
            const bool hit = hover && mouse.x >= mn.x && mouse.x <= mx.x &&
                mouse.y >= mn.y && mouse.y <= mx.y;
            if (hit) hovered = item;
            draw->AddRectFilled(mn, mx, zone_color(zone.site, app.dark), 3);
            if (hit || (app.selection && same(*app.selection, item)))
                draw->AddRect(mn, mx, IM_COL32(255, 255, 255, 255), 3, 0, 1.25f);
            if (right - left > 19) {
                draw->PushClipRect(ImVec2(left + 3, top), ImVec2(right - 2, mx.y), true);
                draw->AddText(ImVec2(left + 5, top + 2), IM_COL32_WHITE, short_name(session, zone.site));
                draw->PopClipRect();
            }
        }
        for (const auto& marker : lane.markers) {
            const double ms = time_ms(session, marker.tick);
            if (ms < app.begin_ms || ms > end_ms) continue;
            const auto x = x_at(ms);
            const float top = y + 3;
            const Selection item{id, marker.site, marker.tick, marker.tick, true};
            const bool hit = hover && std::abs(mouse.x - x) <= 6 &&
                mouse.y >= top - 1 && mouse.y <= top + 12;
            if (hit) hovered = item;
            const ImU32 color = hit || (app.selection && same(*app.selection, item))
                ? IM_COL32_WHITE : IM_COL32(241, 172, 51, 255);
            draw->AddTriangleFilled(ImVec2(x - 5, top), ImVec2(x + 5, top),
                ImVec2(x, top + 10), color);
        }
        y += 24.0f + static_cast<float>(lane_counts.at(id)) * lane_height;
    }
    draw->PopClipRect();
    draw->AddLine(ImVec2(plot_x - 1, origin.y), ImVec2(plot_x - 1, origin.y + total_height), grid);
    if (hovered) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) app.selection = hovered;
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(short_name(session, hovered->site));
        ImGui::Text("%.3f ms%s", hovered->marker ? time_ms(session, hovered->begin)
            : duration_ms(session, hovered->begin, hovered->end), hovered->marker ? " from start" : "");
        ImGui::EndTooltip();
    }
}

void timeline(App& app, const fs::Session& session) {
    if (ImGui::Begin("Timeline")) {
        ImGui::Checkbox("Follow live", &app.follow);
        ImGui::SameLine();
        if (ImGui::Button("Fit recording")) {
            app.begin_ms = 0;
            app.span_ms = std::clamp(time_ms(session, session.latest) * 1.05, min_span_ms, max_span_ms);
            app.follow = false;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("Wheel: zoom   Shift+wheel: scroll   Right drag: pan   Click: inspect");
        if (ImGui::BeginChild("Thread lanes", ImVec2(0, 0),
                ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollWithMouse)) {
            timeline_content(app, session);
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

const fs::Thread* choose_frame_thread(const fs::Session& session) {
    // Multiple frame sources are legal; never interleave unrelated clocks.
    const fs::Thread* first = nullptr;
    for (const auto& entry : session.threads) {
        const auto& thread = entry.second;
        if (thread.frames.size() < 2) continue;
        if (thread.name == "Main" || thread.name == "Game" || thread.name == "Main game") return &thread;
        if (!first) first = &thread;
    }
    return first;
}

bool graphs(const fs::Session& session) {
    bool plotted_gpu = false;
    if (ImGui::Begin("Frames and counters")) {
        const auto* thread = choose_frame_thread(session);
        if (thread) {
            std::vector<double> duration;
            const auto first = thread->frames.size() > 361 ? thread->frames.size() - 361 : 0;
            for (auto i = first + 1; i < thread->frames.size(); ++i)
                duration.push_back(duration_ms(session, thread->frames[i - 1], thread->frames[i]));
            double sum = 0;
            for (const double ms : duration) sum += ms;
            const auto range = std::minmax_element(duration.begin(), duration.end());
            ImGui::Text("Recent frames: %zu  |  avg %.2f ms  |  min %.2f ms  |  max %.2f ms",
                duration.size(), sum / static_cast<double>(duration.size()), *range.first, *range.second);
            if (ImPlot::BeginPlot("Frame history", ImVec2(-1, 143), ImPlotFlags_NoLegend)) {
                ImPlot::SetupAxes("Recent frame", "ms", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
                ImPlot::PlotBars("Duration", duration.data(), static_cast<int>(duration.size()), 0.83);
                ImPlot::EndPlot();
            }
        } else {
            ImGui::TextDisabled("Awaiting at least two frame boundaries on a thread.");
        }
        struct Series {
            std::string title;
            std::vector<double> x;
            std::vector<double> value;
        };
        std::map<std::pair<std::uint32_t, std::uint16_t>, Series> gpu;
        for (const auto& [id, lane] : session.threads) {
            std::size_t tail = 0;
            for (auto it = lane.gpu_frames.rbegin(); it != lane.gpu_frames.rend() && tail < 360; ++it, ++tail) {
                const auto key = std::make_pair(id, it->site);
                auto series = gpu.find(key);
                if (series == gpu.end()) {
                    if (gpu.size() >= 16) continue;
                    std::string title = short_name(session, it->site);
                    title += " [" + (lane.name.empty() ? std::to_string(id) : lane.name) + "]###";
                    title += std::to_string(id) + ":" + std::to_string(it->site);
                    series = gpu.emplace(key, Series{std::move(title), {}, {}}).first;
                }
                series->second.x.push_back(time_ms(session, it->tick));
                series->second.value.push_back(static_cast<double>(it->duration_ns) / 1e6);
            }
        }
        if (gpu.empty()) {
            ImGui::TextDisabled("No GPU frame samples. Enable a renderer integration.");
        } else if (ImPlot::BeginPlot("GPU frame history", ImVec2(-1, 180))) {
            plotted_gpu = true;
            ImPlot::SetupAxes("Observed at (ms)", "GPU duration (ms)", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
            for (auto& [key, series] : gpu) {
                (void)key;
                std::reverse(series.x.begin(), series.x.end());
                std::reverse(series.value.begin(), series.value.end());
                const auto count = static_cast<int>(series.value.size());
                ImPlot::PushStyleVar(ImPlotStyleVar_Marker, ImPlotMarker_Circle);
                ImPlot::PushStyleVar(ImPlotStyleVar_MarkerSize, 2.0f);
                ImPlot::PlotLine(series.title.c_str(), series.x.data(), series.value.data(), count);
                ImPlot::PopStyleVar(2);
            }
            ImPlot::EndPlot();
        }
        std::map<std::pair<std::uint32_t, std::uint16_t>, Series> series;
        for (const auto& [id, lane] : session.threads) {
            std::size_t tail = 0;
            for (auto it = lane.counters.rbegin(); it != lane.counters.rend() && tail < 256; ++it, ++tail) {
                const auto key = std::make_pair(id, it->site);
                auto s = series.find(key);
                if (s == series.end()) {
                    if (series.size() >= 8) continue;
                    std::string title = short_name(session, it->site);
                    title += " [" + (lane.name.empty() ? std::to_string(id) : lane.name) + "]###";
                    title += std::to_string(id) + ":" + std::to_string(it->site);
                    s = series.emplace(key, Series{std::move(title), {}, {}}).first;
                }
                s->second.x.push_back(time_ms(session, it->tick));
                s->second.value.push_back(static_cast<double>(it->value));
            }
        }
        if (!series.empty() && ImPlot::BeginPlot("Counter history", ImVec2(-1, 150))) {
            ImPlot::SetupAxes("Session time (ms)", "Value", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
            for (auto& [key, s] : series) {
                (void)key;
                std::reverse(s.x.begin(), s.x.end());
                std::reverse(s.value.begin(), s.value.end());
                ImPlot::PlotLine(s.title.c_str(), s.x.data(), s.value.data(), static_cast<int>(s.value.size()));
            }
            ImPlot::EndPlot();
        }
    }
    ImGui::End();
    return plotted_gpu;
}

void inspect(const App& app, const fs::Session& session) {
    if (ImGui::Begin("Inspector")) {
        std::uint64_t dropped = session.dropped;
        std::size_t zones = 0;
        for (const auto& entry : session.threads) {
            dropped += entry.second.dropped;
            zones += entry.second.zones.size();
        }
        ImGui::Text("Retained zones: %zu", zones);
        ImGui::Text("Dropped events reported: %llu", static_cast<unsigned long long>(dropped));
        if (dropped) {
            ImGui::TextWrapped("Data was lost. Some nested zones may be incomplete.");
        }
        ImGui::Separator();
        if (app.selection) {
            const auto& selected = *app.selection;
            const auto* site = lookup(session, selected.site);
            const auto thread = session.threads.find(selected.thread);
            ImGui::TextUnformatted(site ? site->name.c_str() : "Unknown site");
            if (thread != session.threads.end())
                ImGui::TextWrapped("Thread: %s", thread->second.name.c_str());
            if (site && !site->file.empty())
                ImGui::TextWrapped("%s:%u", site->file.c_str(), static_cast<unsigned>(site->line));
            ImGui::Text("Time: %.6f ms", time_ms(session, selected.begin));
            if (!selected.marker) {
                ImGui::Text("Inclusive duration: %.6f ms", duration_ms(session, selected.begin, selected.end));
                if (thread != session.threads.end()) {
                    double sum = 0.0, low = std::numeric_limits<double>::infinity(), high = 0;
                    std::size_t count = 0;
                    for (const auto& zone : thread->second.zones) {
                        if (zone.site != selected.site) continue;
                        const double ms = duration_ms(session, zone.begin, zone.end);
                        ++count;
                        sum += ms;
                        low = std::min(low, ms);
                        high = std::max(high, ms);
                    }
                    if (count) {
                        ImGui::Separator();
                        ImGui::TextWrapped("Retained samples on this thread: %zu", count);
                        ImGui::Text("Min: %.4f ms", low);
                        ImGui::Text("Mean: %.4f ms", sum / static_cast<double>(count));
                        ImGui::Text("Max: %.4f ms", high);
                    }
                }
            }
        } else {
            ImGui::TextWrapped("Click a zone or marker to inspect it.");
        }
    }
    ImGui::End();
}

bool received_demo(const fs::Session& session, std::size_t& zones) {
    if (session.threads.size() < 5) return false;
    bool frame = false, counter = false, marker = false, nested = false;
    zones = 0;
    for (const auto& entry : session.threads) {
        const auto& thread = entry.second;
        if (thread.zones.empty()) return false;
        frame |= thread.frames.size() >= 2;
        counter |= !thread.counters.empty();
        marker |= !thread.markers.empty();
        for (const auto& zone : thread.zones) nested |= zone.depth > 0;
        zones += thread.zones.size();
    }
    return frame && counter && marker && nested;
}

int run(const Options& opt) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL initialization: %s\n", SDL_GetError());
        return 1;
    }
    if (!SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE) ||
        !SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3) ||
        !SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3) ||
        !SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1)
#ifdef __APPLE__
        || !SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG)
#endif
        ) {
        std::fprintf(stderr, "SDL OpenGL attributes: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    auto* window = SDL_CreateWindow("FrameScope", 1380, 845,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
        (opt.smoke ? SDL_WINDOW_HIDDEN : 0));
    auto context = window ? SDL_GL_CreateContext(window) : nullptr;
    GL gl;
    if (!context || !SDL_GL_MakeCurrent(window, context) || !gl.load()) {
        std::fprintf(stderr, "OpenGL 3.3 context or entry points unavailable: %s\n", SDL_GetError());
        if (context) SDL_GL_DestroyContext(context);
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_GL_SetSwapInterval(opt.smoke ? 0 : 1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    if (opt.smoke) ImGui::GetIO().IniFilename = nullptr;
    theme(true);
    const bool sdl_backend = ImGui_ImplSDL3_InitForOpenGL(window, context);
    const bool gl_backend = sdl_backend && ImGui_ImplOpenGL3_Init("#version 330 core");

    int result = 0;
    if (!gl_backend) {
        std::fprintf(stderr, "Could not initialize ImGui's SDL/OpenGL backends.\n");
        result = 1;
    } else {
        App app;
        app.port_input = opt.port;
        if (!app.server.listen(opt.port) && opt.smoke) {
            std::fprintf(stderr, "Smoke listener: %s\n", app.server.error().c_str());
            result = 1;
        }
        if ((opt.smoke_capture || opt.smoke_gpu_capture) && !result) {
            std::printf("FrameScope listening: %u\n", static_cast<unsigned>(app.server.port()));
            std::fflush(stdout);
        }
        bool running = !result, received = false;
        unsigned rendered = 0;
        std::size_t zones = 0;
        const auto smoke_start = SDL_GetTicks();
        const auto window_id = SDL_GetWindowID(window);
        while (running) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                ImGui_ImplSDL3_ProcessEvent(&event);
                if (event.type == SDL_EVENT_QUIT ||
                    (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == window_id))
                    running = false;
            }
            if (!running) break;
            app.server.poll();
            const auto& session = app.server.session();
            if (session.serial != app.serial) {
                app.serial = session.serial;
                app.begin_ms = 0;
                app.span_ms = 200;
                app.follow = true;
                app.selection.reset();
            }
            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();
            workspace();
            controls(app, session);
            timeline(app, session);
            const bool plotted_gpu = graphs(session);
            inspect(app, session);
            ImGui::Render();
            int w = 0, h = 0;
            SDL_GetWindowSizeInPixels(window, &w, &h);
            if (w > 0 && h > 0) {
                gl.viewport(0, 0, w, h);
                const float base = app.dark ? 0.075f : 0.94f;
                gl.clear_color(base, base, base, 1.0f);
                gl.clear(GL_COLOR_BUFFER_BIT);
                ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
                const bool swapped = SDL_GL_SwapWindow(window);
                const auto gl_error = opt.smoke ? gl.error() : GL_NO_ERROR;
                if (opt.smoke && (!swapped || gl_error != GL_NO_ERROR)) {
                    std::fprintf(stderr, "OpenGL smoke rendering: %s (GL error 0x%x)\n",
                        SDL_GetError(), static_cast<unsigned>(gl_error));
                    result = 1;
                    running = false;
                }
                ++rendered;
            } else if (opt.smoke) {
                std::fprintf(stderr, "Smoke window did not create a drawable.\n");
                result = 1;
                running = false;
            } else {
                SDL_Delay(15);
            }
            if (opt.smoke_capture || opt.smoke_gpu_capture) {
                if (!result && (opt.smoke_gpu_capture ? plotted_gpu : received_demo(session, zones))) {
                    received = true;
                    running = false;
                } else if (SDL_GetTicks() - smoke_start >= 10000) {
                    running = false;
                } else {
                    SDL_Delay(5);
                }
            } else if (opt.smoke && rendered == 3) {
                running = false;
            }
        }
        if (opt.smoke_gpu_capture && !result) {
            if (received) std::puts("FrameScope GPU capture smoke passed: GPU frame history rendered.");
            else {
                std::fprintf(stderr, "Viewer did not render GPU timing before timeout.\n");
                result = 1;
            }
        } else if (opt.smoke_capture && !result) {
            if (received) {
                std::printf("FrameScope capture smoke passed: %zu threads, %zu closed zones, "
                    "frames, counters, and markers rendered.\n", app.server.session().threads.size(), zones);
            } else {
                std::fprintf(stderr, "Viewer did not receive enough demo traffic before timeout.\n");
                result = 1;
            }
        } else if (opt.smoke && !result) {
            if (rendered == 3) std::puts("FrameScope OpenGL smoke passed (three frames).");
            else {
                std::fprintf(stderr, "Smoke run rendered fewer than three frames.\n");
                result = 1;
            }
        }
    }
    if (gl_backend) ImGui_ImplOpenGL3_Shutdown();
    if (sdl_backend) ImGui_ImplSDL3_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return result;
}
}  // namespace

int main(int argc, char** argv) {
    Options opt;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help" || arg == "-h") { usage(argv[0]); return 0; }
        if (arg == "--smoke") { opt.smoke = true; continue; }
        if (arg == "--smoke-gpu-capture") { opt.smoke = opt.smoke_gpu_capture = true; continue; }
        if (arg == "--smoke-capture") { opt.smoke = opt.smoke_capture = true; continue; }
        if (arg == "--port" && i + 1 < argc && parse_port(argv[++i], opt.port)) continue;
        std::fprintf(stderr, "Unknown option or invalid value: %s\n", argv[i]);
        usage(argv[0]);
        return 2;
    }
    return run(opt);
}

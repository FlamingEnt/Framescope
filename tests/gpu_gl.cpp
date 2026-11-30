// SPDX-License-Identifier: Apache-2.0
// Live GPU producer for an end-to-end FrameScope viewer capture.
#include "framescope_gpu_gl.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_opengl.h>
#include <charconv>
#include <cstdio>
#include <string_view>

namespace {
fs_gpu_gl_proc load_gl(const char* name, void*) {
    return reinterpret_cast<fs_gpu_gl_proc>(SDL_GL_GetProcAddress(name));
}
const void* current_gl(void*) { return SDL_GL_GetCurrentContext(); }

unsigned timed_frames(SDL_Window* window) {
    using ClearColor = void (APIENTRY *)(GLfloat, GLfloat, GLfloat, GLfloat);
    using Clear = void (APIENTRY *)(GLbitfield);
    using Flush = void (APIENTRY *)();
    using GetError = GLenum (APIENTRY *)();
    const auto clear_color = reinterpret_cast<ClearColor>(load_gl("glClearColor", nullptr));
    const auto clear = reinterpret_cast<Clear>(load_gl("glClear", nullptr));
    const auto flush = reinterpret_cast<Flush>(load_gl("glFlush", nullptr));
    const auto get_error = reinterpret_cast<GetError>(load_gl("glGetError", nullptr));
    fs_gpu_gl_timer timer{};
    if (!clear_color || !clear || !flush || !get_error ||
        !fs_gpu_gl_init(&timer, load_gl, current_gl, nullptr)) {
        std::fputs("Desktop OpenGL timestamp queries are unavailable\n", stderr);
        return 0;
    }
    unsigned submitted = 0;
    const auto deadline = SDL_GetTicks() + 3500;
    for (unsigned i = 0; SDL_GetTicks() < deadline && submitted < 24; ++i) {
        const bool measuring = fs_gpu_gl_begin(&timer) != 0;
        for (unsigned phase = 0; phase < 16; ++phase) {
            const float r = static_cast<float>((i + phase) & 15u) / 15.0f;
            clear_color(r, 1.0f - r, 0.25f, 1.0f);
            clear(GL_COLOR_BUFFER_BIT);
        }
        if (measuring) fs_gpu_gl_end(&timer);
        // The harness flushes its own rendering work. The adapter never flushes.
        flush();
        if (!SDL_GL_SwapWindow(window)) {
            std::fprintf(stderr, "GPU smoke buffer swap: %s\n", SDL_GetError());
            submitted = 0;
            break;
        }
        submitted += fs_gpu_gl_poll(&timer);
        if (const auto error = get_error(); error != GL_NO_ERROR) {
            std::fprintf(stderr, "OpenGL error 0x%x during timing\n", static_cast<unsigned>(error));
            submitted = 0;
            break;
        }
        SDL_Delay(3);
    }
    fs_gpu_gl_destroy(&timer);
    return submitted;
}

int run(unsigned short port) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL initialization: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
#ifdef __APPLE__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#endif
    SDL_Window* window = SDL_CreateWindow("FrameScope GPU smoke", 512, 512,
        SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    SDL_GLContext context = window ? SDL_GL_CreateContext(window) : nullptr;
    unsigned samples = 0;
    if (!context || !SDL_GL_MakeCurrent(window, context)) {
        std::fprintf(stderr, "OpenGL 3.3 context unavailable: %s\n", SDL_GetError());
    } else if (!fs_start("127.0.0.1", port, "OpenGL test producer")) {
        std::fputs("FrameScope SDK could not start\n", stderr);
    } else {
        SDL_GL_SetSwapInterval(0);
        FS_THREAD("GPU renderer");
        samples = timed_frames(window);
        SDL_Delay(300);
        fs_stop();
    }
    if (context) SDL_GL_DestroyContext(context);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    if (samples < 8) {
        std::fprintf(stderr, "Only %u valid OpenGL GPU samples (expected at least 8)\n", samples);
        return 1;
    }
    std::printf("OpenGL GPU producer recorded %u nonzero timer-query samples\n", samples);
    return 0;
}
}

int main(int argc, char** argv) {
    unsigned port = 4711;
    if (argc != 1) {
        if (argc == 3 && std::string_view(argv[1]) == "--port") {
            const std::string_view text(argv[2]);
            const auto conversion = std::from_chars(text.data(), text.data() + text.size(), port);
            if (conversion.ec == std::errc{} && conversion.ptr == text.data() + text.size() &&
                port > 0 && port <= 65535) return run(static_cast<unsigned short>(port));
        }
        std::fprintf(stderr, "Usage: %s [--port PORT]\n", argv[0]);
        return 2;
    }
    return run(static_cast<unsigned short>(port));
}

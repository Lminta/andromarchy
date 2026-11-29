// Build on ARM64 Linux with: cc wayland-fps.c -lSDL2 -lGLESv2 -o wayland-fps
// Run in Hyprland with SDL_VIDEODRIVER=wayland, optionally through andromarchy-virgl.
// Space, a mouse click, or a tap toggles the window color while it keeps animating.
#include <SDL2/SDL.h>
#include <GLES3/gl3.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static uint64_t monotonic_ns(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (uint64_t)time.tv_sec * 1000000000 + time.tv_nsec;
}

static int positive_arg(const char *value, int limit)
{
    char *end;
    long number = strtol(value, &end, 10);
    return *end == '\0' && number > 0 && number <= limit ? (int)number : 0;
}

int main(int argc, char **argv)
{
    int width = argc > 1 ? positive_arg(argv[1], 16384) : 960;
    int height = argc > 2 ? positive_arg(argv[2], 16384) : 540;
    int seconds = argc > 3 ? positive_arg(argv[3], 3600) : 8;
    if (!width || !height || !seconds || argc > 4) {
        fprintf(stderr, "Usage: %s [width [height [seconds]]]\n", argv[0]);
        return 1;
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "%s\n", SDL_GetError());
        return 1;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_Window *window = SDL_CreateWindow("Andromarchy FPS", SDL_WINDOWPOS_CENTERED,
                                          SDL_WINDOWPOS_CENTERED, width, height, SDL_WINDOW_OPENGL);
    SDL_GLContext context = window ? SDL_GL_CreateContext(window) : NULL;
    if (!context) {
        fprintf(stderr, "%s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_GL_SetSwapInterval(1);
    SDL_GL_GetDrawableSize(window, &width, &height);
    printf("%s, %dx%d, swap interval %d\n", glGetString(GL_RENDERER), width, height, SDL_GL_GetSwapInterval());
    fflush(stdout);

    const uint64_t warmup = monotonic_ns() + UINT64_C(3000000000);
    const uint64_t duration = (uint64_t)seconds * UINT64_C(1000000000);
    uint64_t start = 0, end = 0;
    unsigned int frames = 0, measured = 0, reactions = 0;
    while (!start || end - start < duration) {
        SDL_Event event;
        uint64_t action_ns = 0;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT)
                goto done;
            if ((event.type == SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym == SDLK_SPACE) ||
                (event.type == SDL_MOUSEBUTTONDOWN && event.button.which != SDL_TOUCH_MOUSEID) ||
                (event.type == SDL_FINGERDOWN && event.tfinger.touchId != SDL_MOUSE_TOUCHID)) {
                action_ns = monotonic_ns();
                reactions++;
                break;
            }
        }

        float phase = (frames++ % 120) / 119.f;
        if (!reactions)
            glClearColor(phase, 0.25f, 0.6f, 1);
        else if (reactions % 2)
            glClearColor(0.05f, 1.f, 0.1f + 0.3f * phase, 1);
        else
            glClearColor(0.65f, 0.03f, 0.1f + 0.3f * phase, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        SDL_GL_SwapWindow(window);
        end = monotonic_ns();
        if (action_ns) {
            printf("guest_reaction %u %.2f ms from event receipt to swap return "
                   "(receipt_ns %" PRIu64 " swap_return_ns %" PRIu64 ")\n",
                   reactions, (end - action_ns) / 1e6, action_ns, end);
            fflush(stdout);
        }
        if (!start && end >= warmup)
            start = end;
        else if (start)
            measured++;
    }

done:
    if (measured) {
        printf("window_ns %" PRIu64 " %" PRIu64 "\n", start, end);
        printf("%u client swaps in %.3f s, %.2f swaps/s\n", measured,
               (end - start) / 1e9, measured * 1e9 / (end - start));
    }
    SDL_GL_DeleteContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return measured ? 0 : 1;
}

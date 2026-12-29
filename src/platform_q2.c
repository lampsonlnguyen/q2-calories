/* SPDX-License-Identifier: GPL-3.0-only
 * Framebuffer and input, after q2-utilities, which follows q2-groovebox and q2-fidget by Diamond Bond. */
#include "app.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define Q2_APP_ID "calories"
#include "q2_app_dir.h"
#define INPUT_SOCKET "/tmp/q2-calories.input.sock"

static volatile sig_atomic_t stopping;
static void stop(int sig) { (void)sig; stopping = 1; }

static int64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int input_socket(void)
{
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    struct sockaddr_un address = {.sun_family = AF_UNIX, .sun_path = INPUT_SOCKET};
    if (fd < 0)
        return -1;
    unlink(INPUT_SOCKET);
    if (!bind(fd, (struct sockaddr *)&address, sizeof address))
        return fd;
    close(fd);
    return -1;
}

/* "" without the file, or when it is longer than size holds */
static void read_text(const char *path, char *text, size_t size)
{
    size_t length = 0;
    FILE *file = fopen(path, "r");
    if (file) {
        length = fread(text, 1, size, file);
        fclose(file);
    }
    text[length < size ? length : 0] = '\0';
}

static void configure(struct app *app, int minute)
{
    static char config[32768], card[16385];
    read_text(LOOK_CONFIG, config, sizeof config);
    read_text(LOOK_CARD, card, sizeof card);
    app_config(app, config, card, minute);
}

static int failed(const char *message)
{
    FILE *file = fopen(q2_app_path("launch-error.txt"), "w");
    if (file) {
        fprintf(file, "%s\n", message);
        fclose(file);
    }
    return 1;
}

/* The screen has two pages, shown in turn where the driver can. */
static struct {
    int fb;
    struct fb_var_screeninfo var;
    uint32_t *memory;
    unsigned stride, visible;
    bool can_pan;
} panel;

static void show(const struct app *app)
{
    unsigned back = !panel.can_pan || panel.visible ? 0 : WIDTH;
    if (!panel.can_pan)
        back = panel.visible;
    app_draw(app, panel.memory + back * panel.stride, panel.stride, monotonic_ms());
    if (!panel.can_pan)
        return;
    panel.var.yoffset = back;
    if (!ioctl(panel.fb, FBIOPAN_DISPLAY, &panel.var))
        panel.visible = back;
    else {
        panel.can_pan = false;
        app_draw(app, panel.memory + panel.visible * panel.stride, panel.stride, monotonic_ms());
    }
}

int main(void)
{
    static struct app app;
    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
    unlink(q2_app_path("launch-error.txt"));
    struct sigaction action = {.sa_handler = stop};
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    signal(SIGPIPE, SIG_IGN); /* with NOSIGNAL libcurl leaves it to us */

    int fb = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    struct fb_fix_screeninfo fix;
    if (fb < 0)
        return failed("Could not open /dev/fb0");
    if (ioctl(fb, FBIOGET_VSCREENINFO, &panel.var) || ioctl(fb, FBIOGET_FSCREENINFO, &fix))
        return failed("Could not read the framebuffer's settings");
    const struct fb_var_screeninfo *var = &panel.var;
    if (var->xres != HEIGHT || var->yres != WIDTH || var->xoffset || var->bits_per_pixel != 32 || var->red.offset != 16 ||
        fix.line_length % 4 || fix.line_length < HEIGHT * 4)
        return failed("Unsupported framebuffer size or pixel format");
    unsigned rows = fix.smem_len / fix.line_length, front = var->yoffset;
    if (rows > var->yres_virtual)
        rows = var->yres_virtual;
    if (rows < WIDTH || front > rows - WIDTH)
        return failed("Unsupported framebuffer layout");
    uint32_t *memory = mmap(NULL, fix.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    if (memory == MAP_FAILED)
        return failed("Could not map the framebuffer");
    panel.fb = fb;
    panel.memory = memory;
    panel.stride = fix.line_length / 4;
    panel.visible = front;
    panel.can_pan = rows >= 2 * WIDTH && (front == 0 || front == WIDTH);
    int input = input_socket();
    if (input < 0)
        return failed("Could not open the input socket");

    time_t date = time(NULL);
    struct tm now;
    localtime_r(&date, &now);
    mkdir(q2_app_path("userdata"), 0755);
    app_init(&app, q2_app_dir(), &now);
    snprintf(app.exchange, sizeof app.exchange, Q2_CARD_ROOT "/Calories");
    static char built_in[512];
    snprintf(built_in, sizeof built_in, "%s", q2_app_path("defaults/foods.tsv"));
    const struct change *got = NULL;
    int minute = -1, result = 0, got_count = 0;
    while (!stopping && !app.quit) {
        date = time(NULL);
        localtime_r(&date, &now);
        if (minute != now.tm_hour * 60 + now.tm_min) {
            minute = now.tm_hour * 60 + now.tm_min;
            configure(&app, minute); /* Light Mode can follow the clock */
            app_clock(&app, &now);
        }
        if (app.syncing && !sync_poll(&app.servers)) {
            app_syncing(&app, false);
            got_count = sync_changes(&got);
        }
        if (got_count && app_got(&app, got, got_count))
            got_count = 0;
        if (app.sync_wanted && !app.syncing && !got_count) {
            if (sync_start(&app.servers, app.diary.folder, built_in, app.today))
                app_syncing(&app, true);
            app.sync_wanted = false;
        }
        int wait = app_tick(&app, monotonic_ms());
        show(&app);
        if (app.work) {
            app_work(&app);
            continue;
        }
        if (wait < 0)
            wait = (60 - now.tm_sec % 60) * 1000;
        if (app.syncing && wait > 250)
            wait = 250;
        struct pollfd ready = {.fd = input, .events = POLLIN};
        int events = poll(&ready, 1, wait);
        if ((events < 0 && errno != EINTR) || (events > 0 && !(ready.revents & POLLIN))) {
            result = failed("The input socket stopped responding");
            break;
        }
        /* All that waits, then one picture. */
        for (int left = events > 0 ? 32 : 0; left && !stopping && !app.quit; --left) {
            char message[64];
            ssize_t n = recv(input, message, sizeof message - 1, MSG_DONTWAIT);
            if (n <= 0)
                break;
            message[n] = '\0';
            app_input(&app, message, monotonic_ms());
        }
    }
    sync_stop();
    if (panel.visible != front) {
        panel.var.yoffset = front;
        ioctl(fb, FBIOPAN_DISPLAY, &panel.var);
    }
    close(input);
    unlink(INPUT_SOCKET);
    munmap(memory, fix.smem_len);
    close(fb);
    _exit(result); /* not through exit(): a request that was left behind may still use what its handlers clean up */
}

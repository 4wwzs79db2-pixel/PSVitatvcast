#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/display.h>
#include <psp2/sysmodule.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/ctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCREEN_W 960
#define SCREEN_H 544
#define PITCH    960
#define FB_RAW_BYTES (PITCH * SCREEN_H * 4)
#define FB_ALIGN_256K ((FB_RAW_BYTES + 0x3FFFFu) & ~0x3FFFFu)

#define PPM_HEADER_MAX 64
#define PPM_RGB_BYTES (SCREEN_W * SCREEN_H * 3)

static unsigned int make_abgr(unsigned char r, unsigned char g, unsigned char b) {
    return (0xFFu << 24) | ((unsigned int)b << 16) | ((unsigned int)g << 8) | (unsigned int)r;
}

static void draw_test_scene(unsigned int *fb, int tick) {
    unsigned int bg = make_abgr(16, 120, 48);      // Groen baggrund
    unsigned int bar = make_abgr(255, 220, 40);   // Gul bevægelig bjælke

    int bar_w = 120;
    int bar_x = (tick * 16) % (SCREEN_W - bar_w);

    for (int y = 0; y < SCREEN_H; y++) {
        unsigned int *row = fb + (y * PITCH);
        for (int x = 0; x < SCREEN_W; x++) {
            if (x >= bar_x && x < bar_x + bar_w && y > 140 && y < 404) {
                row[x] = bar;
            } else {
                row[x] = bg;
            }
        }
    }
}

static volatile int state = 0;   // 0 = blaa, 1 = groen, -1 = roed
static volatile int running = 1;
static volatile int anim_tick = 0;
static unsigned int *g_fb = NULL;

static int send_all(int sock, const char *data, int len) {
    int sent = 0;
    while (sent < len) {
        int n = sceNetSend(sock, data + sent, len - sent, 0);
        if (n <= 0) {
            return -1;
        }
        sent += n;
    }
    return 0;
}

static int http_thread(SceSize args, void *argp) {
    sceKernelDelayThread(1000 * 1000);

    if (sceSysmoduleLoadModule(SCE_SYSMODULE_NET) < 0) {
        state = -1;
        return 0;
    }

    size_t net_pool_size = 2 * 1024 * 1024;
    void *net_mem = malloc(net_pool_size);
    if (!net_mem) {
        state = -1;
        return 0;
    }

    SceNetInitParam initparam;
    initparam.memory = net_mem;
    initparam.size = net_pool_size;
    initparam.flags = 0;

    if (sceNetInit(&initparam) < 0) {
        free(net_mem);
        state = -1;
        return 0;
    }

    if (sceNetCtlInit() < 0) {
        sceNetTerm();
        free(net_mem);
        state = -1;
        return 0;
    }

    int sock = sceNetSocket("tvcast_srv", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (sock < 0) {
        sceNetCtlTerm();
        sceNetTerm();
        free(net_mem);
        state = -1;
        return 0;
    }

    int opt = 1;
    sceNetSetsockopt(sock, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &opt, sizeof(opt));

    SceNetSockaddrIn addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_len = sizeof(addr);
    addr.sin_family = SCE_NET_AF_INET;
    addr.sin_port = sceNetHtons(8080);
    addr.sin_addr.s_addr = SCE_NET_INADDR_ANY;

    if (sceNetBind(sock, (SceNetSockaddr *)&addr, sizeof(addr)) < 0 ||
        sceNetListen(sock, 4) < 0) {
        sceNetSocketClose(sock);
        sceNetCtlTerm();
        sceNetTerm();
        free(net_mem);
        state = -1;
        return 0;
    }

    unsigned char *rgb_buf = (unsigned char *)malloc(PPM_RGB_BYTES);
    if (!rgb_buf) {
        sceNetSocketClose(sock);
        sceNetCtlTerm();
        sceNetTerm();
        free(net_mem);
        state = -1;
        return 0;
    }

    state = 1;

    const char *html_page =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/html; charset=utf-8\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n\r\n"
        "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<style>body{margin:0;background:#000;color:#fff;font-family:sans-serif;text-align:center;}</style></head>"
        "<body>"
        "<p style='margin:8px;font-size:14px;'>PS Vita TV Cast - Test 1</p>"
        "<canvas id='c' width='960' height='544' style='width:100%;max-width:1280px;background:#111;'></canvas>"
        "<script>"
        "const canvas = document.getElementById('c');"
        "const ctx = canvas.getContext('2d');"
        "async function pollFrame() {"
        "  try {"
        "    const res = await fetch('/frame.ppm?t=' + Date.now(), { cache: 'no-store' });"
        "    const buf = new Uint8Array(await res.arrayBuffer());"
        "    let newlines = 0, i = 0;"
        "    while (i < buf.length && newlines < 3) { if (buf[i++] === 10) newlines++; }"
        "    const pixels = buf.subarray(i);"
        "    const img = ctx.createImageData(960, 544);"
        "    let p = 0;"
        "    for (let j = 0; j < pixels.length; j += 3) {"
        "      img.data[p++] = pixels[j];"
        "      img.data[p++] = pixels[j + 1];"
        "      img.data[p++] = pixels[j + 2];"
        "      img.data[p++] = 255;"
        "    }"
        "    ctx.putImageData(img, 0, 0);"
        "  } catch (e) {}"
        "  setTimeout(pollFrame, 120);"
        "}"
        "pollFrame();"
        "</script></body></html>";

    char ppm_header[PPM_HEADER_MAX];
    int hdr_len = snprintf(ppm_header, sizeof(ppm_header), "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);

    char http_img_hdr[256];
    int total_body_len = hdr_len + PPM_RGB_BYTES;
    int http_hdr_len = snprintf(
        http_img_hdr,
        sizeof(http_img_hdr),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/octet-stream\r\n"
        "Content-Length: %d\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n\r\n",
        total_body_len
    );

    while (running) {
        SceNetSockaddrIn client_addr;
        unsigned int addr_len = sizeof(client_addr);
        int client = sceNetAccept(sock, (SceNetSockaddr *)&client_addr, &addr_len);
        if (client >= 0) {
            char req[512];
            int r = sceNetRecv(client, req, sizeof(req) - 1, 0);
            if (r > 0) {
                req[r] = '\0';
                if (strncmp(req, "GET /frame.ppm", 14) == 0 && g_fb) {
                    int idx = 0;
                    for (int y = 0; y < SCREEN_H; y++) {
                        unsigned int *row = g_fb + (y * PITCH);
                        for (int x = 0; x < SCREEN_W; x++) {
                            unsigned int px = row[x];
                            rgb_buf[idx++] = (unsigned char)(px & 0xFFu);         // R
                            rgb_buf[idx++] = (unsigned char)((px >> 8) & 0xFFu);  // G
                            rgb_buf[idx++] = (unsigned char)((px >> 16) & 0xFFu); // B
                        }
                    }
                    send_all(client, http_img_hdr, http_hdr_len);
                    send_all(client, ppm_header, hdr_len);
                    send_all(client, (const char *)rgb_buf, PPM_RGB_BYTES);
                } else {
                    send_all(client, html_page, (int)strlen(html_page));
                }
            }
            sceNetSocketClose(client);
        } else {
            sceKernelDelayThread(50 * 1000);
        }
    }

    free(rgb_buf);
    sceNetSocketClose(sock);
    sceNetCtlTerm();
    sceNetTerm();
    free(net_mem);
    return 0;
}

int main(int argc, char *argv[]) {
    SceUID memblock = sceKernelAllocMemBlock(
        "fb",
        SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,
        FB_ALIGN_256K,
        NULL
    );

    void *fb_base = NULL;
    if (memblock < 0 || sceKernelGetMemBlockBase(memblock, &fb_base) < 0 || !fb_base) {
        sceKernelExitProcess(0);
        return 0;
    }
    unsigned int *fb = (unsigned int *)fb_base;
    g_fb = fb;

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);

    SceUID thid = sceKernelCreateThread("tvcast_http", http_thread, 0x10000100, 0x10000, 0, 0, NULL);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, NULL);
    } else {
        state = -1;
    }

    SceDisplayFrameBuf framebuf;
    memset(&framebuf, 0, sizeof(framebuf));
    framebuf.size = sizeof(framebuf);
    framebuf.base = fb;
    framebuf.pitch = PITCH;
    framebuf.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    framebuf.width = SCREEN_W;
    framebuf.height = SCREEN_H;

    SceCtrlData pad;
    int frame_counter = 0;
    while (1) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        if (pad.buttons & SCE_CTRL_START) {
            break;
        }

        if (state == 1) {
            if ((frame_counter % 4) == 0) {
                anim_tick++;
            }
            draw_test_scene(fb, anim_tick);
        } else if (state == -1) {
            unsigned int red = make_abgr(150, 24, 24);
            for (int i = 0; i < PITCH * SCREEN_H; i++) fb[i] = red;
        } else {
            unsigned int blue = make_abgr(24, 64, 140);
            for (int i = 0; i < PITCH * SCREEN_H; i++) fb[i] = blue;
        }

        sceDisplaySetFrameBuf(&framebuf, SCE_DISPLAY_SETBUF_NEXTFRAME);
        sceDisplayWaitVblankStart();
        frame_counter++;
    }

    running = 0;
    g_fb = NULL;
    if (thid >= 0) {
        sceKernelWaitThreadEnd(thid, NULL, NULL);
        sceKernelDeleteThread(thid);
    }

    sceKernelFreeMemBlock(memblock);
    sceKernelExitProcess(0);
    return 0;
}

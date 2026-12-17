#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/display.h>
#include <psp2/sysmodule.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/ctrl.h>
#include <stdlib.h>
#include <string.h>

#define SCREEN_W 960
#define SCREEN_H 544
#define PITCH    960
#define FB_RAW_BYTES (PITCH * SCREEN_H * 4)
#define FB_ALIGN_256K ((FB_RAW_BYTES + 0x3FFFFu) & ~0x3FFFFu)

static unsigned int make_abgr(unsigned char r, unsigned char g, unsigned char b) {
    return (0xFFu << 24) | ((unsigned int)b << 16) | ((unsigned int)g << 8) | (unsigned int)r;
}

static void fill_fb(unsigned int *fb, unsigned int color) {
    for (int i = 0; i < PITCH * SCREEN_H; i++) {
        fb[i] = color;
    }
}

// 0 = blaa (starter), 1 = groen (klar paa port 8080), -1 = roed (fejl)
static volatile int state = 0;
static volatile int running = 1;

static int http_thread(SceSize args, void *argp) {
    sceKernelDelayThread(1000 * 1000);

    if (sceSysmoduleLoadModule(SCE_SYSMODULE_NET) < 0) {
        state = -1;
        return 0;
    }

    void *net_mem = malloc(1024 * 1024);
    if (!net_mem) {
        state = -1;
        return 0;
    }

    SceNetInitParam initparam;
    initparam.memory = net_mem;
    initparam.size = 1024 * 1024;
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

    if (sceNetBind(sock, (SceNetSockaddr *)&addr, sizeof(addr)) < 0) {
        sceNetSocketClose(sock);
        sceNetCtlTerm();
        sceNetTerm();
        free(net_mem);
        state = -1;
        return 0;
    }

    if (sceNetListen(sock, 4) < 0) {
        sceNetSocketClose(sock);
        sceNetCtlTerm();
        sceNetTerm();
        free(net_mem);
        state = -1;
        return 0;
    }

    state = 1;

    const char *response =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/html; charset=utf-8\r\n"
        "Connection: close\r\n\r\n"
        "<!DOCTYPE html><html><body style='background:#111;color:#0f0;font-family:sans-serif;text-align:center;padding-top:50px;'>"
        "<h1>PS Vita TV Cast</h1>"
        "<p>Det virker! Forbundet til din PS Vita.</p>"
        "</body></html>";

    while (running) {
        SceNetSockaddrIn client_addr;
        unsigned int addr_len = sizeof(client_addr);
        int client = sceNetAccept(sock, (SceNetSockaddr *)&client_addr, &addr_len);
        if (client >= 0) {
            char buf[512];
            sceNetRecv(client, buf, sizeof(buf) - 1, 0);
            sceNetSend(client, response, strlen(response), 0);
            sceNetSocketClose(client);
        } else {
            sceKernelDelayThread(100 * 1000);
        }
    }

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
    while (1) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        if (pad.buttons & SCE_CTRL_START) {
            break;
        }

        unsigned int col;
        if (state == 1) {
            col = make_abgr(16, 120, 48);      // Groen
        } else if (state == -1) {
            col = make_abgr(150, 24, 24);     // Roed
        } else {
            col = make_abgr(24, 64, 140);     // Blaa
        }

        fill_fb(fb, col);
        sceDisplaySetFrameBuf(&framebuf, SCE_DISPLAY_SETBUF_NEXTFRAME);
        sceDisplayWaitVblankStart();
    }

    running = 0;
    if (thid >= 0) {
        sceKernelWaitThreadEnd(thid, NULL, NULL);
        sceKernelDeleteThread(thid);
    }

    sceKernelFreeMemBlock(memblock);
    sceKernelExitProcess(0);
    return 0;
}

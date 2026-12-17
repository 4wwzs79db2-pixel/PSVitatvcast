#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/sysmodule.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/ctrl.h>
#include <vita2d.h>
#include <string.h>

// 0 = starter (blaa), 1 = klar paa port 8080 (groen), -1 = fejl (roed)
static volatile int state = 0;
static volatile int running = 1;

static int http_thread(SceSize args, void *argp) {
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);

    static char net_mem[1024 * 1024];
    SceNetInitParam initparam;
    initparam.memory = net_mem;
    initparam.size = sizeof(net_mem);
    initparam.flags = 0;

    if (sceNetInit(&initparam) < 0) {
        state = -1;
        return 0;
    }

    if (sceNetCtlInit() < 0) {
        state = -1;
        return 0;
    }

    int sock = sceNetSocket("tvcast_srv", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (sock < 0) {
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
        state = -1;
        sceNetSocketClose(sock);
        return 0;
    }

    if (sceNetListen(sock, 4) < 0) {
        state = -1;
        sceNetSocketClose(sock);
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
    return 0;
}

int main(int argc, char *argv[]) {
    vita2d_init();
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);

    SceUID thid = sceKernelCreateThread("tvcast_http", http_thread, 0x10000100, 0x10000, 0, 0, NULL);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, NULL);
    } else {
        state = -1;
    }

    SceCtrlData pad;
    while (1) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        if (pad.buttons & SCE_CTRL_START) {
            break;
        }

        if (state == 1) {
            vita2d_set_clear_color(RGBA8(16, 120, 48, 255));
        } else if (state == -1) {
            vita2d_set_clear_color(RGBA8(150, 24, 24, 255));
        } else {
            vita2d_set_clear_color(RGBA8(24, 64, 140, 255));
        }

        vita2d_start_drawing();
        vita2d_clear_screen();
        vita2d_end_drawing();
        vita2d_swap_buffers();
    }

    running = 0;
    if (thid >= 0) {
        sceKernelWaitThreadEnd(thid, NULL, NULL);
        sceKernelDeleteThread(thid);
    }

    vita2d_fini();
    sceKernelExitProcess(0);
    return 0;
}

#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/sysmodule.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <string.h>
#include <stdio.h>

static SceUID thid = -1;
static int running = 1;
static void *net_mem = NULL;

static void write_status(const char *msg) {
    SceUID fd = sceIoOpen("ux0:tvcast_status.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, msg, strlen(msg));
        sceIoClose(fd);
    }
}

static int server_thread(SceSize args, void *argp) {
    // Vent 5 sekunder så SceShell, ux0: og Wi-Fi er helt klar
    sceKernelDelayThread(5 * 1000 * 1000);
    write_status("1: Traad startet\n");

    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);

    SceNetInitParam initparam;
    static char net_buffer[1024 * 1024];
    initparam.memory = net_buffer;
    initparam.size = sizeof(net_buffer);
    initparam.flags = 0;
    sceNetInit(&initparam);
    sceNetCtlInit();
    write_status("2: Netvaerk initialiseret\n");

    int s = sceNetSocket("tvcast_http", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (s < 0) {
        write_status("FEJL: Kunne ikke oprette socket\n");
        return 0;
    }

    int opt = 1;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &opt, sizeof(opt));

    SceNetSockaddrIn addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_len = sizeof(addr);
    addr.sin_family = SCE_NET_AF_INET;
    addr.sin_port = sceNetHtons(8080);
    addr.sin_addr.s_addr = SCE_NET_INADDR_ANY;

    if (sceNetBind(s, (SceNetSockaddr *)&addr, sizeof(addr)) < 0) {
        write_status("FEJL: Kunne ikke binde port 8080\n");
        sceNetSocketClose(s);
        return 0;
    }

    if (sceNetListen(s, 5) < 0) {
        write_status("FEJL: Kunne ikke lytte paa port 8080\n");
        sceNetSocketClose(s);
        return 0;
    }

    write_status("3: KLAR! Lytter paa port 8080\n");

    const char *html_response =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/html; charset=utf-8\r\n"
        "Connection: close\r\n\r\n"
        "<!DOCTYPE html><html><body style='background:#111;color:#0f0;font-family:sans-serif;text-align:center;padding-top:50px;'>"
        "<h1>PS Vita TV Cast</h1>"
        "<p>Forbindelse til din PS Vita er oprettet!</p>"
        "</body></html>";

    while (running) {
        SceNetSockaddrIn client_addr;
        unsigned int addrlen = sizeof(client_addr);
        int client = sceNetAccept(s, (SceNetSockaddr *)&client_addr, &addrlen);
        if (client >= 0) {
            char req[512];
            sceNetRecv(client, req, sizeof(req) - 1, 0);
            sceNetSend(client, html_response, strlen(html_response), 0);
            sceNetSocketClose(client);
        } else {
            sceKernelDelayThread(100 * 1000);
        }
    }

    sceNetSocketClose(s);
    return 0;
}

void _start() __attribute__((weak, alias("module_start")));

int module_start(SceSize argc, const void *args) {
    thid = sceKernelCreateThread("tvcast_thread", server_thread, 0x10000100, 0x10000, 0, 0, NULL);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, NULL);
    }
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize argc, const void *args) {
    running = 0;
    if (thid >= 0) {
        sceKernelWaitThreadEnd(thid, NULL, NULL);
        sceKernelDeleteThread(thid);
    }
    return SCE_KERNEL_STOP_SUCCESS;
}

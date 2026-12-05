// upnp_probe.exe [PORT=27016] [HOLD_SECONDS=20] [loop]: tests the netplay DLL's UPnP code (upnp.c) on this network's
// router: finds it, adds the game's forward (UDP PORT to this PC, "MP3 Online", 1 hour), checks the router lists it,
// sends a packet to the router's internet address to see if it comes back in, then removes the forward and checks
// it's gone. Build: clang -O2 -static -o upnp_probe.exe upnp_probe.c -lws2_32 -lwinhttp (MSYS2 clang64).
// Tests without a router: MP3NET_UPNP_SSDP=127.0.0.1:PORT with tools/fake_igd.py PORT.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void say(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}
#include "upnp.c"

int main(int argc, char** argv) {
    WSADATA wsa;
    int port = argc > 1 ? atoi(argv[1]) : 27016, hold = argc > 2 ? atoi(argv[2]) : 20;
    int loop = argc > 3 && !strcmp(argv[3], "loop");  // (listening on a port: Windows Firewall may ask first)
    char ip[INET_ADDRSTRLEN] = "?", lan[INET_ADDRSTRLEN] = "?";
    DWORD t0;
    SOCKET s;
    struct sockaddr_in me;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    // the game's socket stand-in: listening on the port, as the host's game would be
    s = loop ? socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP) : INVALID_SOCKET;
    memset(&me, 0, sizeof me);
    me.sin_family = AF_INET;
    me.sin_port = htons((u_short)port);
    if (loop && bind(s, (struct sockaddr*)&me, sizeof me) != 0) printf("(port %d is in use here; testing anyway)\n", port);
    printf("asking the router to forward UDP port %d to this PC ...\n", port);
    t0 = GetTickCount();
    upnp_open((uint16_t)port, "upnp_probe_state.txt");
    while (g_upnp_state == 1 && GetTickCount() - t0 < 15000) Sleep(100);
    printf("took %lu ms\n", (unsigned long)(GetTickCount() - t0));
    if (g_upnp_state != 2) {
        printf("RESULT: no forward: %s\n", g_upnp_why[0] ? g_upnp_why : "(still working after 15 s)");
        return 1;
    }
    inet_ntop(AF_INET, &g_upnp_ext_ip, ip, sizeof ip);
    inet_ntop(AF_INET, &g_upnp_lan, lan, sizeof lan);
    printf("router: %s\ncontrol: %s\nservice: %s\nthis PC: %s\nrouter's internet address: %s%s\nforwarded port: %u\n",
           g_upnp_router, g_upnp_ctrl, g_upnp_svc, lan, ip,
           upnp_is_private(g_upnp_ext_ip) ? " (NOT an internet address: another router or the internet company is "
                                            "in front, so the forward won't help)"
                                          : "",
           ntohs(g_upnp_ext_port));
    printf("router lists the forward: %s\n", upnp_is_ours(ntohs(g_upnp_ext_port)) == 1 ? "yes" : "NO");
    if (loop) {  // loop-back: to our own internet address from another socket (needs the router to loop back; not required)
        SOCKET o = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        struct sockaddr_in to;
        fd_set fs;
        struct timeval tv = {1, 0};
        char buf[64];
        memset(&to, 0, sizeof to);
        to.sin_family = AF_INET;
        to.sin_port = g_upnp_ext_port;
        to.sin_addr.s_addr = g_upnp_ext_ip;
        sendto(o, "mp3-upnp-probe", 14, 0, (struct sockaddr*)&to, sizeof to);
        FD_ZERO(&fs);
        FD_SET(s, &fs);
        printf("a packet sent to %s:%u came back in through the forward: %s\n", ip, ntohs(g_upnp_ext_port),
               select(0, &fs, NULL, NULL, &tv) > 0 && recv(s, buf, sizeof buf, 0) > 0
                   ? "yes"
                   : "no (many routers don't loop back; not needed for play)");
        closesocket(o);
    }
    printf("holding the forward for %d s ...\n", hold);
    Sleep((DWORD)hold * 1000);
    upnp_close(8000);
    printf("removed: %s\n", upnp_is_ours(ntohs(g_upnp_ext_port)) == -1 ? "yes (the router no longer lists it)"
                                                                      : "NO (still listed)");
    printf("state file left: %s\n", GetFileAttributesA("upnp_probe_state.txt") == INVALID_FILE_ATTRIBUTES ? "no" : "YES");
    if (loop) closesocket(s);
    return 0;
}

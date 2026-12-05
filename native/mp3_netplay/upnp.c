// UPnP on the host (netplay Phase 5 step 2): ask the home router to forward the game's UDP port to this PC while
// hosting, so players get in directly with just the invite code. Included by punch.c (needs say()); also built on
// its own into tools' upnp_probe.exe (native/mp3_netplay/upnp_probe.c) to test a router.
//
// How: an SSDP search on the home network finds the router ("Internet Gateway Device"); its description file names
// the control address of its WANIPConnection (or WANPPPConnection) service; SOAP calls to it ask for the router's
// internet address (GetExternalIPAddress) and add the forward (AddPortMapping: UDP, the game's port, to this PC,
// described "MP3 Online", for 1 hour, renewed every 20 minutes while the game runs). Everything runs on its own
// thread with 2.5 s timeouts: the game never waits on the router.
//
// Removing it: the forward ends by itself an hour after the game stops renewing it. The forward's details are kept
// in a file (upnp_open's state_path); the next start removes a forward left there (a crash, or a router that only
// does permanent forwards), and so can the launcher once the game has closed (upnp_remove_saved).
// Off: MP3NET_UPNP=0.
#include <winhttp.h>

#define UPNP_DESC "MP3 Online"
#define UPNP_LEASE 3600
#define UPNP_RENEW_MS (20 * 60 * 1000)

static volatile LONG g_upnp_state;  // 0 off, 1 working, 2 forward in place, 3 failed
static uint32_t g_upnp_ext_ip;      // the router's internet address (network order); 0 = unknown
static uint16_t g_upnp_ext_port;    // the forwarded port (network order)
static char g_upnp_why[160];        // when it failed: why (plain words)
static char g_upnp_router[96];      // the router's name, for the log
static char g_upnp_ctrl[512], g_upnp_svc[128], g_upnp_state_path[MAX_PATH];
static uint32_t g_upnp_lan;         // this PC's address towards the router (network order)
static uint16_t g_upnp_port;        // the game's port (host order)
static HANDLE g_upnp_thread, g_upnp_quit;

// ---- HTTP (WinHTTP, no proxy: the router is on the home network) ----
static int upnp_http(const char* url, const char* method, const char* headers, const char* body, char* out, int cap) {
    wchar_t wurl[600], host[256], path[512], wh[400];
    URL_COMPONENTS u;
    HINTERNET s = NULL, c = NULL, r = NULL;
    DWORD code = 0, len = sizeof code;
    int n = 0;
    out[0] = 0;
    MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 600);
    memset(&u, 0, sizeof u);
    u.dwStructSize = sizeof u;
    u.lpszHostName = host, u.dwHostNameLength = 256;
    u.lpszUrlPath = path, u.dwUrlPathLength = 512;
    if (!WinHttpCrackUrl(wurl, 0, 0, &u)) return -1;
    if (!(s = WinHttpOpen(L"mp3-online-upnp", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME,
                          WINHTTP_NO_PROXY_BYPASS, 0)))
        return -1;
    WinHttpSetTimeouts(s, 2500, 2500, 2500, 2500);
    if ((c = WinHttpConnect(s, host, u.nPort, 0)) &&
        (r = WinHttpOpenRequest(c, method[0] == 'P' ? L"POST" : L"GET", path, NULL, WINHTTP_NO_REFERER,
                                WINHTTP_DEFAULT_ACCEPT_TYPES, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0))) {
        if (headers) MultiByteToWideChar(CP_UTF8, 0, headers, -1, wh, 400);
        if (WinHttpSendRequest(r, headers ? wh : WINHTTP_NO_ADDITIONAL_HEADERS, headers ? (DWORD)-1L : 0,
                               (LPVOID)body, body ? (DWORD)strlen(body) : 0, body ? (DWORD)strlen(body) : 0, 0) &&
            WinHttpReceiveResponse(r, NULL)) {
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                &code, &len, WINHTTP_NO_HEADER_INDEX);
            for (;;) {
                DWORD avail = 0, got = 0;
                if (!WinHttpQueryDataAvailable(r, &avail) || !avail || n + 1 >= cap) break;
                if (avail > (DWORD)(cap - 1 - n)) avail = (DWORD)(cap - 1 - n);
                if (!WinHttpReadData(r, out + n, avail, &got) || !got) break;
                n += (int)got;
            }
            out[n] = 0;
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return code ? (int)code : -1;
}

// The text between <tag> and </tag> (any namespace prefix on the tag), after `from`; 1 = found.
static int upnp_tag(const char* xml, const char* tag, char* out, int cap) {
    const char* p = xml;
    size_t tl = strlen(tag);
    while ((p = strchr(p, '<'))) {
        const char* q = p + 1;
        const char* colon = NULL;
        const char* e = q;
        while (*e && *e != '>' && *e != ' ' && *e != '/') {
            if (*e == ':') colon = e;
            e++;
        }
        if (colon) q = colon + 1;
        if ((size_t)(e - q) == tl && !_strnicmp(q, tag, tl) && *e != '/') {
            const char* v = strchr(e, '>');
            const char* end;
            int n;
            if (!v) return 0;
            v++;
            end = strchr(v, '<');
            if (!end) return 0;
            n = (int)(end - v);
            if (n >= cap) n = cap - 1;
            memcpy(out, v, (size_t)n);
            out[n] = 0;
            while (n && (out[n - 1] == ' ' || out[n - 1] == '\r' || out[n - 1] == '\n' || out[n - 1] == '\t')) out[--n] = 0;
            return 1;
        }
        p++;
    }
    return 0;
}

// A SOAP call to the router's connection service. Returns the HTTP status; the UPnP error code (e.g. 718) in *err.
static int upnp_soap(const char* action, const char* args, char* out, int cap, int* err) {
    char body[1600], hdr[300], e[16];
    int st;
    snprintf(body, sizeof body,
             "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
             "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:%s xmlns:u=\"%s\">%s</u:%s>"
             "</s:Body></s:Envelope>\r\n",
             action, g_upnp_svc, args, action);
    snprintf(hdr, sizeof hdr, "Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"%s#%s\"\r\n", g_upnp_svc,
             action);
    st = upnp_http(g_upnp_ctrl, "POST", hdr, body, out, cap);
    *err = st != 200 && upnp_tag(out, "errorCode", e, sizeof e) ? atoi(e) : 0;
    return st;
}

// ---- finding the router ----
static int upnp_url_base(const char* url, char* out, int cap) {  // "http://host:port" of a URL
    const char* p = strstr(url, "://");
    const char* e;
    if (!p) return 0;
    e = strchr(p + 3, '/');
    if (!e) e = url + strlen(url);
    if ((int)(e - url) >= cap) return 0;
    memmove(out, url, (size_t)(e - url));  // (out may be url)
    out[e - url] = 0;
    return 1;
}
static int upnp_try_location(const char* loc) {  // 1 = the router's connection service found there
    static char xml[65536];
    char base[256], url_base[256], ctrl[400], svc[128], name[96] = "";
    const char* p;
    if (upnp_http(loc, "GET", NULL, NULL, xml, sizeof xml) != 200) return 0;
    if (!upnp_url_base(loc, base, sizeof base)) return 0;
    if (upnp_tag(xml, "URLBase", url_base, sizeof url_base) && upnp_url_base(url_base, url_base, sizeof url_base))
        strcpy(base, url_base);
    upnp_tag(xml, "friendlyName", name, sizeof name);
    // the first WANIPConnection / WANPPPConnection service, and the controlURL inside its <service> block
    for (p = xml; (p = strstr(p, "<serviceType>")); p++) {
        const char* v = p + 13;
        const char* end = strstr(v, "</serviceType>");
        const char* block_end = strstr(v, "</service>");
        if (!end || !block_end || end - v >= (int)sizeof svc) continue;
        memcpy(svc, v, (size_t)(end - v));
        svc[end - v] = 0;
        if (!strstr(svc, ":WANIPConnection:") && !strstr(svc, ":WANPPPConnection:")) continue;
        {
            char block[2048];
            int bn = (int)(block_end - v);
            if (bn >= (int)sizeof block) bn = (int)sizeof block - 1;
            memcpy(block, v, (size_t)bn);
            block[bn] = 0;
            if (!upnp_tag(block, "controlURL", ctrl, sizeof ctrl)) continue;
        }
        if (!strncmp(ctrl, "http", 4)) {
            snprintf(g_upnp_ctrl, sizeof g_upnp_ctrl, "%s", ctrl);
        } else {
            snprintf(g_upnp_ctrl, sizeof g_upnp_ctrl, "%s%s%s", base, ctrl[0] == '/' ? "" : "/", ctrl);
        }
        snprintf(g_upnp_svc, sizeof g_upnp_svc, "%s", svc);
        snprintf(g_upnp_router, sizeof g_upnp_router, "%s", name[0] ? name : "a router");
        {  // our own address towards the router: what the route to it uses
            char hostport[256], *h = strstr(base, "://") + 3, *colon;
            struct sockaddr_in to, me;
            int len = sizeof me;
            SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            snprintf(hostport, sizeof hostport, "%s", h);
            if ((colon = strchr(hostport, ':'))) *colon = 0;
            memset(&to, 0, sizeof to);
            to.sin_family = AF_INET;
            to.sin_port = htons(1900);
            inet_pton(AF_INET, hostport, &to.sin_addr);
            g_upnp_lan = 0;
            if (s != INVALID_SOCKET && connect(s, (struct sockaddr*)&to, sizeof to) == 0 &&
                getsockname(s, (struct sockaddr*)&me, &len) == 0)
                g_upnp_lan = me.sin_addr.s_addr;
            if (s != INVALID_SOCKET) closesocket(s);
        }
        return g_upnp_lan != 0;
    }
    return 0;
}
static int upnp_discover(void) {
    static const char* const targets[] = {"urn:schemas-upnp-org:device:InternetGatewayDevice:1",
                                          "urn:schemas-upnp-org:device:InternetGatewayDevice:2",
                                          "urn:schemas-upnp-org:service:WANIPConnection:1"};
    char locs[6][300];
    int nloc = 0;
    struct sockaddr_in to;
    DWORD t0 = GetTickCount();
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(1900);
    inet_pton(AF_INET, "239.255.255.250", &to.sin_addr);
    {  // tests: MP3NET_UPNP_SSDP=ip:port = ask there (tools/fake_igd.py) instead of the whole home network
        char t[64], *colon;
        if (GetEnvironmentVariableA("MP3NET_UPNP_SSDP", t, sizeof t) && (colon = strchr(t, ':'))) {
            *colon = 0;
            inet_pton(AF_INET, t, &to.sin_addr);
            to.sin_port = htons((u_short)atoi(colon + 1));
        }
    }
    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < 3; i++) {
            char m[300];
            int n = snprintf(m, sizeof m,
                             "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
                             "ST: %s\r\n\r\n",
                             targets[i]);
            sendto(s, m, n, 0, (struct sockaddr*)&to, sizeof to);
        }
        while (GetTickCount() - t0 < (round ? 2500u : 1000u) && nloc < 6) {
            fd_set fs;
            struct timeval tv = {0, 200000};
            char buf[1500];
            int n;
            FD_ZERO(&fs);
            FD_SET(s, &fs);
            if (select(0, &fs, NULL, NULL, &tv) <= 0) {
                if (nloc && GetTickCount() - t0 > 800) break;  // answers came and then stopped
                continue;
            }
            if ((n = recv(s, buf, sizeof buf - 1, 0)) <= 0) continue;
            buf[n] = 0;
            for (char* l = buf; l && *l; l = strstr(l, "\r\n") ? strstr(l, "\r\n") + 2 : NULL) {
                if (!_strnicmp(l, "LOCATION:", 9)) {
                    char* v = l + 9;
                    char* e = strstr(v, "\r\n");
                    int dup = 0;
                    while (*v == ' ') v++;
                    if (!e || e - v >= 300 || e - v < 8) break;
                    *e = 0;
                    for (int k = 0; k < nloc; k++) dup |= !strcmp(locs[k], v);
                    if (!dup) snprintf(locs[nloc++], 300, "%s", v);
                    *e = '\r';
                    break;
                }
            }
        }
        if (nloc) break;
    }
    closesocket(s);
    if (!nloc) return 0;
    for (int k = 0; k < nloc; k++)
        if (upnp_try_location(locs[k])) return 1;
    return -1;  // found something, but not a router that does forwards
}

// ---- the forward ----
static int upnp_add(uint16_t ext, int lease, int* err) {
    char args[700], out[4096], ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &g_upnp_lan, ip, sizeof ip);
    snprintf(args, sizeof args,
             "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol>"
             "<NewInternalPort>%u</NewInternalPort><NewInternalClient>%s</NewInternalClient><NewEnabled>1</NewEnabled>"
             "<NewPortMappingDescription>" UPNP_DESC "</NewPortMappingDescription><NewLeaseDuration>%d"
             "</NewLeaseDuration>",
             ext, g_upnp_port, ip, lease);
    return upnp_soap("AddPortMapping", args, out, sizeof out, err) == 200;
}
static int upnp_delete(uint16_t ext) {
    char args[300], out[2048];
    int err;
    snprintf(args, sizeof args,
             "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol>", ext);
    return upnp_soap("DeletePortMapping", args, out, sizeof out, &err) == 200;
}
// Is the forward of `ext` one of ours (to this PC, described MP3 Online)?  1 yes, 0 someone else's, -1 none / unknown
static int upnp_is_ours(uint16_t ext) {
    char args[300], out[4096], client[64] = "", desc[96] = "", ip[INET_ADDRSTRLEN];
    int err;
    snprintf(args, sizeof args,
             "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol>", ext);
    if (upnp_soap("GetSpecificPortMappingEntry", args, out, sizeof out, &err) != 200) return -1;
    upnp_tag(out, "NewInternalClient", client, sizeof client);
    upnp_tag(out, "NewPortMappingDescription", desc, sizeof desc);
    inet_ntop(AF_INET, &g_upnp_lan, ip, sizeof ip);
    return !strcmp(client, ip) && !strcmp(desc, UPNP_DESC);
}
static void upnp_save(uint16_t ext) {  // "<control url> <service> <port>" (or nothing: removed)
    FILE* f;
    if (!g_upnp_state_path[0]) return;
    if (!ext) {
        DeleteFileA(g_upnp_state_path);
        return;
    }
    if ((f = fopen(g_upnp_state_path, "w"))) {
        fprintf(f, "%s %s %u\n", g_upnp_ctrl, g_upnp_svc, ext);
        fclose(f);
    }
}
static int upnp_is_private(uint32_t ip) {  // ip in network order: home / shared addresses, not the internet
    uint8_t a = (uint8_t)ip, b = (uint8_t)(ip >> 8);
    return !ip || a == 10 || a == 127 || (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168) ||
           (a == 100 && b >= 64 && b < 128) || (a == 169 && b == 254);
}

static DWORD WINAPI upnp_thread(LPVOID arg) {
    char out[4096], t[64];
    int err = 0, found, lease = UPNP_LEASE;
    uint16_t ext = 0;
    (void)arg;
    found = upnp_discover();
    if (found <= 0) {
        snprintf(g_upnp_why, sizeof g_upnp_why,
                 found ? "the router doesn't offer port forwarding (UPnP)" : "no router answered (UPnP is off in it, "
                                                                             "or this network has none)");
        InterlockedExchange(&g_upnp_state, 3);
        return 0;
    }
    if (upnp_soap("GetExternalIPAddress", "", out, sizeof out, &err) == 200 &&
        upnp_tag(out, "NewExternalIPAddress", t, sizeof t))
        inet_pton(AF_INET, t, &g_upnp_ext_ip);
    {  // a forward left by an earlier game (crash): remove it if it's still ours
        FILE* f = g_upnp_state_path[0] ? fopen(g_upnp_state_path, "r") : NULL;
        if (f) {
            char ctrl[512], svc[128];
            unsigned old = 0;
            if (fscanf(f, "%511s %127s %u", ctrl, svc, &old) == 3 && !strcmp(ctrl, g_upnp_ctrl) && old &&
                upnp_is_ours((uint16_t)old) == 1 && upnp_delete((uint16_t)old))
                say("network: removed the router forward an earlier game left (port %u)\n", old);
            fclose(f);
            upnp_save(0);
        }
    }
    // our port, else one of the next few (when someone else already has it); a router that only does permanent
    // forwards (error 725) gets one with no time limit (removed by the next start or the launcher)
    for (int i = 0; i < 10 && !ext; i++) {
        uint16_t p = (uint16_t)(g_upnp_port + i);
        if (upnp_add(p, lease, &err)) {
            ext = p;
        } else if (err == 725 && lease) {
            lease = 0, i--;
        } else if (err == 718 && upnp_is_ours(p) == 1 && upnp_delete(p) && upnp_add(p, lease, &err)) {
            ext = p;
        } else if (err != 718) {
            break;
        }
    }
    if (!ext) {
        snprintf(g_upnp_why, sizeof g_upnp_why, "the router refused the forward (error %d)", err);
        InterlockedExchange(&g_upnp_state, 3);
        return 0;
    }
    g_upnp_ext_port = htons(ext);
    upnp_save(ext);
    InterlockedExchange(&g_upnp_state, 2);
    // renew until upnp_close (a 1-hour forward; a permanent one needs no renewing)
    while (WaitForSingleObject(g_upnp_quit, lease ? UPNP_RENEW_MS : INFINITE) == WAIT_TIMEOUT)
        upnp_add(ext, lease, &err);
    if (upnp_delete(ext)) upnp_save(0);
    InterlockedExchange(&g_upnp_state, 0);
    return 0;
}

// Start (own thread): forward UDP `port` to this PC. state_path: where to keep the forward's details (or NULL).
static void upnp_open(uint16_t port, const char* state_path) {
    char e[8];
    if (g_upnp_thread) return;
    if (GetEnvironmentVariableA("MP3NET_UPNP", e, sizeof e) && !atoi(e)) return;
    g_upnp_port = port;
    snprintf(g_upnp_state_path, sizeof g_upnp_state_path, "%s", state_path ? state_path : "");
    g_upnp_quit = CreateEventA(NULL, TRUE, FALSE, NULL);
    InterlockedExchange(&g_upnp_state, 1);
    g_upnp_thread = CreateThread(NULL, 0, upnp_thread, NULL, 0, NULL);
    if (!g_upnp_thread) InterlockedExchange(&g_upnp_state, 0);
}
// Remove the forward, waiting at most wait_ms (then the 1-hour limit or the next start removes it).
static void upnp_close(DWORD wait_ms) {
    if (!g_upnp_thread) return;
    SetEvent(g_upnp_quit);
    WaitForSingleObject(g_upnp_thread, wait_ms);
}

"""A pretend home router with UPnP port forwarding, on this PC, for testing the netplay DLL's upnp.c without a real
router (the user's has UPnP off).

python -I fake_igd.py [SSDP_PORT=19000] [--ext IP] [--taken PORT] [--permanent-only] [--private] [--log FILE]
                      [--state FILE]

Answers an SSDP search (M-SEARCH, unicast to 127.0.0.1:SSDP_PORT; point the game at it with
MP3NET_UPNP_SSDP=127.0.0.1:SSDP_PORT) with the address of its description file, served over HTTP on the next port
(SSDP_PORT+1), naming a WANIPConnection:1 service. Its SOAP control handles GetExternalIPAddress, AddPortMapping,
DeletePortMapping and GetSpecificPortMappingEntry like a real router, with the UPnP error codes:
  --ext IP: the "internet address" it reports (stun = this PC's real one; default 203.0.113.7, as if a VPN; --private: 10.0.0.2, as behind another router)
  --taken PORT: that port is already forwarded to another PC (AddPortMapping on it: error 718)
  --permanent-only: forwards with a time limit are refused (error 725), as some routers do
Forwards it holds are written to --state FILE (JSON) after every change, so a test can check what's left.
Forwards nothing for real.
"""
import json, re, socket, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

args = sys.argv[1:]
ssdp_port = int(args[0]) if args and not args[0].startswith('--') else 19000
http_port = ssdp_port + 1
opt = lambda k, d=None: args[args.index(k) + 1] if k in args else d
ext_ip = '10.0.0.2' if '--private' in args else opt('--ext', '203.0.113.7')
if ext_ip == 'stun':  # this PC's real internet address (as a real router would report it), asked of a STUN server
    import os, struct
    q = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    q.settimeout(2)
    tid = os.urandom(12)
    q.sendto(struct.pack('>HHI', 1, 0, 0x2112A442) + tid, ('stun.l.google.com', 19302))
    d = q.recv(2048)
    k = 20
    while k + 4 <= len(d):
        t, n = struct.unpack('>HH', d[k:k + 4])
        if t == 0x20:
            ext_ip = socket.inet_ntoa(bytes(b ^ m for b, m in zip(d[k + 8:k + 12], (0x21, 0x12, 0xA4, 0x42))))
        k += 4 + n
taken = int(opt('--taken', '0'))
permanent_only = '--permanent-only' in args
logf = open(opt('--log'), 'a', encoding='utf-8') if opt('--log') else None
state_file = opt('--state')
SVC = 'urn:schemas-upnp-org:service:WANIPConnection:1'
maps = {}  # ext port -> dict
if taken:
    maps[taken] = {'client': '192.168.1.99', 'port': taken, 'desc': 'someone else', 'lease': 0}
lock = threading.Lock()


def log(s):
    if logf:
        logf.write('%.3f %s\n' % (time.time(), s))
        logf.flush()


def save():
    if state_file:
        json.dump({str(k): v for k, v in maps.items()}, open(state_file, 'w'), indent=1)


DESC = '''<?xml version="1.0"?>
<root xmlns="urn:schemas-upnp-org:device-1-0"><specVersion><major>1</major><minor>0</minor></specVersion>
<device><deviceType>urn:schemas-upnp-org:device:InternetGatewayDevice:1</deviceType><friendlyName>Pretend Router
</friendlyName><deviceList><device><deviceType>urn:schemas-upnp-org:device:WANDevice:1</deviceType><deviceList><device>
<deviceType>urn:schemas-upnp-org:device:WANConnectionDevice:1</deviceType><serviceList>
<service><serviceType>urn:schemas-upnp-org:service:WANCommonInterfaceConfig:1</serviceType>
<controlURL>/wancic</controlURL></service>
<service><serviceType>%s</serviceType><serviceId>urn:upnp-org:serviceId:WANIPConn1</serviceId>
<controlURL>/ctl/IPConn</controlURL><SCPDURL>/scpd.xml</SCPDURL></service>
</serviceList></device></deviceList></device></deviceList></device></root>''' % SVC


def arg(body, name):
    m = re.search(r'<(?:\w+:)?%s>([^<]*)</' % name, body)
    return m.group(1).strip() if m else ''


def soap_ok(action, inner=''):
    return 200, ('<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body>'
                 '<u:%sResponse xmlns:u="%s">%s</u:%sResponse></s:Body></s:Envelope>' % (action, SVC, inner, action))


def soap_err(code, text):
    return 500, ('<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body>'
                 '<s:Fault><faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail><UPnPError '
                 'xmlns="urn:schemas-upnp-org:control-1-0"><errorCode>%d</errorCode><errorDescription>%s'
                 '</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>' % (code, text))


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def reply(self, code, body, ctype='text/xml; charset="utf-8"'):
        b = body.encode()
        self.send_response(code)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        log('GET %s' % self.path)
        if self.path == '/desc.xml':
            self.reply(200, DESC)
        else:
            self.reply(404, 'no')

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get('Content-Length', 0))).decode('utf-8', 'replace')
        action = (self.headers.get('SOAPAction', '').strip('"').split('#') + [''])[1]
        if self.path != '/ctl/IPConn':
            self.reply(404, 'no')
            return
        with lock:
            if action == 'GetExternalIPAddress':
                r = soap_ok(action, '<NewExternalIPAddress>%s</NewExternalIPAddress>' % ext_ip)
            elif action == 'AddPortMapping':
                p, lease = int(arg(body, 'NewExternalPort')), int(arg(body, 'NewLeaseDuration') or 0)
                client = arg(body, 'NewInternalClient')
                if arg(body, 'NewProtocol') != 'UDP':
                    r = soap_err(402, 'Invalid Args')
                elif permanent_only and lease:
                    r = soap_err(725, 'OnlyPermanentLeasesSupported')
                elif p in maps and maps[p]['client'] != client:
                    r = soap_err(718, 'ConflictInMappingEntry')
                else:
                    renew = p in maps
                    maps[p] = {'client': client, 'port': int(arg(body, 'NewInternalPort')),
                               'desc': arg(body, 'NewPortMappingDescription'), 'lease': lease}
                    save()
                    r = soap_ok(action)
                    log('forward %s %d -> %s:%s lease %d' % ('renewed' if renew else 'added', p, client,
                                                             maps[p]['port'], lease))
            elif action == 'DeletePortMapping':
                p = int(arg(body, 'NewExternalPort'))
                if p in maps:
                    del maps[p]
                    save()
                    r = soap_ok(action)
                    log('forward removed %d' % p)
                else:
                    r = soap_err(714, 'NoSuchEntryInArray')
            elif action == 'GetSpecificPortMappingEntry':
                p = int(arg(body, 'NewExternalPort'))
                m = maps.get(p)
                r = soap_ok(action, '<NewInternalPort>%d</NewInternalPort><NewInternalClient>%s</NewInternalClient>'
                            '<NewEnabled>1</NewEnabled><NewPortMappingDescription>%s</NewPortMappingDescription>'
                            '<NewLeaseDuration>%d</NewLeaseDuration>' % (m['port'], m['client'], m['desc'], m['lease'])
                            ) if m else soap_err(714, 'NoSuchEntryInArray')
            else:
                r = soap_err(401, 'Invalid Action')
        if action != 'AddPortMapping' or r[0] != 200:
            log('%s -> %d' % (action, r[0]))
        self.reply(*r)


def ssdp():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(('127.0.0.1', ssdp_port))
    while True:
        d, a = s.recvfrom(2000)
        if d.startswith(b'M-SEARCH'):
            st = re.search(rb'ST: *([^\r\n]+)', d)
            s.sendto(('HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nST: %s\r\nUSN: uuid:pretend-router::%s\r\n'
                      'EXT:\r\nSERVER: fake_igd/1.0 UPnP/1.0\r\nLOCATION: http://127.0.0.1:%d/desc.xml\r\n\r\n' % (
                          st.group(1).decode() if st else 'upnp:rootdevice', 'igd', http_port)).encode(), a)


save()
threading.Thread(target=ssdp, daemon=True).start()
print('pretend router: SSDP 127.0.0.1:%d, HTTP %d, internet address %s' % (ssdp_port, http_port, ext_ip), flush=True)
ThreadingHTTPServer(('127.0.0.1', http_port), H).serve_forever()

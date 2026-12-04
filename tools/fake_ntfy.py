"""A tiny stand-in for ntfy.sh on this PC, for testing the netplay mailbox (Phase 5) without using up ntfy.sh's
daily limits.

python -I fake_ntfy.py [PORT=8790] [--log FILE] [--drop N]

Speaks the two calls the netplay DLL uses:
  POST /<topic>            body = the note; stored and passed on to every reader of that topic
  GET  /<topic>/json?since=all   the stored notes as JSON lines, then each new one as it comes (held open, with a
                           keepalive line every 45 s like ntfy)
Point the games at it with MP3NET_MAILBOX=http://127.0.0.1:PORT (np_test: --mailbox local).
--drop N: lose every Nth posted note (tests that a lost note is posted again). Notes live only in memory.
"""
import json, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

lock = threading.Condition()
notes = {}  # topic -> [line, ...]
posts = [0]
args = sys.argv[1:]
port = int(args[0]) if args and not args[0].startswith('--') else 8790
drop = int(args[args.index('--drop') + 1]) if '--drop' in args else 0
logf = open(args[args.index('--log') + 1], 'a', encoding='utf-8') if '--log' in args else None


def log(s):
    if logf:
        logf.write('%.3f %s\n' % (time.time(), s))
        logf.flush()


class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def do_POST(self):
        topic = self.path.strip('/').split('?')[0]
        body = self.rfile.read(int(self.headers.get('Content-Length', 0))).decode('utf-8', 'replace')
        posts[0] += 1
        lost = drop and posts[0] % drop == 0
        line = json.dumps({'id': '%x' % posts[0], 'time': int(time.time()), 'event': 'message', 'topic': topic,
                           'message': body}, separators=(',', ':'))
        if not lost:
            with lock:
                notes.setdefault(topic, []).append(line)
                lock.notify_all()
        log('POST %s %d bytes%s' % (topic[:16], len(body), ' (dropped)' if lost else ''))
        out = line.encode() + b'\n'
        self.send_response(200)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(out)))
        self.end_headers()
        self.wfile.write(out)

    def do_GET(self):
        parts = self.path.split('?')[0].strip('/').split('/')
        if len(parts) != 2 or parts[1] != 'json':
            self.send_error(404)
            return
        topic = parts[0]
        log('GET %s' % topic[:16])
        self.send_response(200)
        self.send_header('Content-Type', 'application/x-ndjson')
        self.send_header('Transfer-Encoding', 'chunked')
        self.end_headers()

        def chunk(b):
            self.wfile.write(b'%x\r\n%s\r\n' % (len(b), b))
            self.wfile.flush()
        try:
            chunk(json.dumps({'event': 'open', 'topic': topic}).encode() + b'\n')
            sent, last = 0, time.time()
            while True:
                with lock:
                    lock.wait_for(lambda: len(notes.get(topic, [])) > sent, timeout=1)
                    new = notes.get(topic, [])[sent:]
                for l in new:
                    chunk(l.encode() + b'\n')
                sent += len(new)
                if time.time() - last >= 45:
                    chunk(json.dumps({'event': 'keepalive', 'topic': topic}).encode() + b'\n')
                    last = time.time()
        except (ConnectionError, OSError):
            log('GET %s closed' % topic[:16])


print('fake ntfy on http://127.0.0.1:%d' % port, flush=True)
ThreadingHTTPServer(('127.0.0.1', port), H).serve_forever()

"""Observe only a private browser test page; input comes from the compositor."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import secrets
import threading


class BrowserInputFixture:
    def __init__(self, *, bottom_right=False):
        self.state = None
        position = ('position:fixed;right:32px;bottom:16px;width:100px' if bottom_right
                    else 'width:90%;margin-top:24px')
        token = '/' + secrets.token_hex(24)
        owner = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_GET(self):
                if self.path != token:
                    self.send_error(404)
                    return
                page = '''<!doctype html><meta charset="utf-8"><title>TiPE owned Zen input</title>
<style>html,body{background:white;color:black}body{margin:24px}
input{font:24px sans-serif;''' + position + '''}</style>
<input autofocus aria-label="TiPE test"><script>
const e=document.querySelector('input'); const events=[];
function report(){fetch(location.pathname,{method:'POST',body:JSON.stringify({
 value:e.value,focused:document.activeElement===e,events})});}
for(const t of ['input','compositionstart','compositionupdate','compositionend'])
 e.addEventListener(t,x=>{events.push({type:t,data:x.data,value:e.value});report();});
e.addEventListener('focus',report); e.addEventListener('blur',report);
window.addEventListener('load',()=>{e.focus();report();});
</script>'''
                page = page.encode()
                self.send_response(200)
                self.send_header('Content-Type', 'text/html; charset=utf-8')
                self.send_header('Content-Length', str(len(page)))
                self.end_headers()
                self.wfile.write(page)

            def do_POST(self):
                if self.path != token:
                    self.send_error(404)
                    return
                length = int(self.headers.get('Content-Length', '0'))
                if not 0 < length < 1_000_000:
                    self.send_error(413)
                    return
                owner.state = json.loads(self.rfile.read(length))
                self.send_response(204)
                self.end_headers()

        self.server = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        self.url = f'http://127.0.0.1:{self.server.server_port}{token}'
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def close(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()

"""Lo que hay entre la consola y el servidor: un tunel con TLS, o alguien que altera los datos."""
import re, socket, ssl, subprocess, threading


def make_cert(folder, kind):
    args = {"ec": ["ec", "-pkeyopt", "ec_paramgen_curve:prime256v1"], "rsa": ["rsa:2048"]}[kind]
    pem, key, crt = (folder / f"{kind}.{x}" for x in ("pem", "key", "crt"))
    subprocess.run(["openssl", "req", "-x509", "-nodes", "-days", "2", "-subj", "/CN=prueba", "-newkey", *args,
                    "-keyout", key, "-out", crt], check=True, capture_output=True)
    pem.write_bytes(key.read_bytes() + crt.read_bytes())
    return pem


def read_http(c):
    """Una peticion o respuesta entera: cabeceras y cuerpo."""
    data = b""
    while b"\r\n\r\n" not in data:
        d = c.recv(65536)
        if not d:
            return None
        data += d
    head, _, body = data.partition(b"\r\n\r\n")
    need = int(re.search(rb"Content-Length: (\d+)", head)[1])
    while len(body) < need:
        body += c.recv(65536)
    return head + b"\r\n\r\n", body


class Proxy:
    """Lo que hay entre la consola y el servidor: un tunel, o alguien con malas intenciones.
    change(ruta, cabeceras, cuerpo) devuelve los bytes que ve la consola, o None para cortar."""

    def __init__(self, target, change=None, cert=None, one_shot=False):
        self.target, self.change, self.one_shot, self.connections = target, change, one_shot, 0
        self.ctx = None
        if cert:
            self.ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            self.ctx.load_cert_chain(cert)
        self.ls = socket.create_server(("127.0.0.1", 0))
        self.port = self.ls.getsockname()[1]
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                c, _ = self.ls.accept()
            except OSError:
                return
            self.connections += 1
            threading.Thread(target=self.serve, args=(c,), daemon=True).start()

    def serve(self, c):
        try:
            c.settimeout(10)
            if self.ctx:
                c = self.ctx.wrap_socket(c, server_side=True)
            while req := read_http(c):
                with socket.create_connection(("127.0.0.1", self.target)) as u:
                    u.sendall(req[0] + req[1])
                    head, body = read_http(u)
                ans = self.change(req[0].split()[1].decode(), head, body) if self.change else head + body
                if ans:
                    c.sendall(ans)
                if not ans or self.one_shot:
                    break
        except (OSError, TypeError):
            pass
        finally:
            c.close()

    def close(self):
        self.ls.close()


def chunked(path, head, body):
    head = re.sub(rb"Content-Length: \d+", b"Transfer-Encoding: chunked", head)
    out, i, n = head, 0, 1
    while i < len(body):
        part = body[i:i + n]
        out += b"%x\r\n%s\r\n" % (len(part), part)
        i, n = i + n, n * 3 + 1
    return out + b"0\r\n\r\n"

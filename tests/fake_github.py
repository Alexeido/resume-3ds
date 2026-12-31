"""A fake GitHub with what common/github.c uses, as strict as the real one according to its
documentation: https://docs.github.com/en/rest and GraphQL's createCommitOnBranch mutation."""
import base64, hashlib, json, re, secrets, sys, threading, time
from email.utils import formatdate
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

QUERY = "mutation($i:CreateCommitOnBranchInput!){createCommitOnBranch(input:$i){commit{oid}}}"


def blob_sha(data):
    return hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()


class Repo:
    def __init__(self, name, private=True, branch="main", granted=True):
        self.name, self.private, self.branch, self.granted = name, private, branch, granted
        self.commits, self.head, self.log = {}, None, []

    def add(self, files, message):
        oid = hashlib.sha1(f"{self.head}{message}{secrets.token_hex(4)}".encode()).hexdigest()
        self.commits[oid], self.head = files, oid
        self.log.append(message)
        return oid

    @property
    def files(self):
        return self.commits[self.head]


class GitHub(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, *repos):
        super().__init__(("127.0.0.1", 0), Handler)
        self.repos = {r.name: r for r in repos}
        self.port, self.lock, self.requests = self.server_port, threading.RLock(), []
        self.lumaLatest = "v13.5"
        self.luma = {}  # Luma version -> hash of its pm folder
        self.icons = {}  # of 3dsdb: (kind, Title ID) -> JPEG
        self.access, self.refresh, self.pending = set(), set(), {}
        self.expiring, self.waits, self.deny, self.interval = True, 1, None, 5
        self.release = None     # (version, {file: contents}) published in any repository
        self.issues = []        # where the app sends its reports: [title, body, comment...]
        self.before = None      # before(path): to step in halfway; returns a status, "cut" or "swallow"
        threading.Thread(target=self.serve_forever, daemon=True).start()

    def handle_error(self, request, client_address):
        if not isinstance(sys.exc_info()[1], ConnectionError):  # consoles that lose power drop the connection without warning
            super().handle_error(request, client_address)

    def grant(self, whole=False):
        out = {"access_token": ("gho_" if whole else "ghu_") + secrets.token_hex(18), "token_type": "bearer", "scope": ""}
        self.access.add(out["access_token"])
        if self.expiring:
            out |= {"expires_in": 28800, "refresh_token": "ghr_" + secrets.token_hex(38), "refresh_token_expires_in": 15897600}
            self.refresh.add(out["refresh_token"])
        out["scope"] = "repo" if whole else ""
        return out


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def reply(self, status, body, kind="application/json; charset=utf-8", chunk=False, close=False):
        data = body if isinstance(body, bytes) else body.encode() if isinstance(body, str) else json.dumps(body).encode()
        if self.swallow:  # it was done, but the response never arrives
            self.close_connection = True
            self.connection.close()
            return
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("content-security-policy", "default-src 'none'; " + "x" * 3000)
        if close:
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(data)
            self.close_connection = True
        elif chunk:
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            for i in range(0, len(data), 7001):
                self.wfile.write(b"%x\r\n%s\r\n" % (len(data[i:i + 7001]), data[i:i + 7001]))
            self.wfile.write(b"0\r\n\r\n")
        else:
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

    def do_GET(self):
        gh, self.swallow = self.server, False
        n = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(n)
        assert len(body) == n
        with gh.lock:
            gh.requests.append(f"{self.command} {self.path}")
            act = gh.before and gh.before(f"{self.command} {self.path}")
            if act == "cut":
                self.close_connection = True
                self.connection.close()
                return
            self.swallow = act == "swallow"
            if isinstance(act, int):
                return self.reply(act, {"message": "no"})
            if not self.headers.get("User-Agent"):
                return self.reply(403, "Request forbidden by administrative rules.")
            url = urlsplit(self.path)
            if url.path.startswith("/login/"):
                return self.login(url.path, {k: v[0] for k, v in parse_qs(body.decode()).items()})
            m = re.fullmatch(r"/([^/]+/[^/]+)/releases/(latest/download|download/v([\d.]+))/(.+)", url.path)
            if m:  # the first hop gives the version and the second one goes to another site, with a very long address
                version, files = gh.release or ("", {})
                if m[4] not in files or m[3] not in (None, version):
                    return self.reply(404, {"message": "Not Found"})
                return self.move(f"https://github.com/{m[1]}/releases/download/v{version}/{m[4]}" if not m[3] else
                                 f"https://release-assets.githubusercontent.com/asset/{m[4]}?jwt={'x' * 900}")
            if url.path.startswith("/asset/"):
                return self.reply(200, gh.release[1][url.path[7:]], "application/octet-stream")
            if url.path == "/repos/LumaTeam/Luma3DS/releases/latest":
                assert "Authorization" not in self.headers
                return self.reply(200, {"url": "x", "author": {"login": "y"}, "tag_name": gh.lumaLatest, "assets": [{"name": "z", "tag_name": "v99.0"}], "body": "w" * 5000})
            if url.path == "/repos/LumaTeam/Luma3DS/contents/sysmodules":  # without a token too
                assert "Authorization" not in self.headers
                pm = gh.luma.get(url.query.removeprefix("ref=v"))
                return self.reply(200, [{"name": n, "path": f"sysmodules/{n}", "sha": s, "_links": {"self": "x"}} for n, s in
                                        (("loader", "1" * 40), ("pm", pm), ("sm", "2" * 40))]) if pm else self.reply(404, {"message": "Not Found"})
            m = re.fullmatch(r"/ghost-land/3dsdb/[0-9a-f]{40}/db/3ds/([a-z-]+)/([0-9A-F]{16})/icon.jpg", url.path)
            if m:  # raw.githubusercontent.com: anybody can ask, and it is told nothing about who does
                assert "Authorization" not in self.headers
                return self.reply(200, gh.icons[m[1], m[2]], "image/jpeg") if (m[1], m[2]) in gh.icons else self.reply(404, "404: Not Found")
            token = re.fullmatch(r"Bearer (\S+)", self.headers.get("Authorization", ""))
            if not token or token[1] not in gh.access:
                return self.reply(401, {"message": "Bad credentials", "status": "401"}, close=True)  # this is how the real one answers: without a length
            self.whole = token[1].startswith("gho_")
            self.api(url, body)

    do_POST = do_PUT = do_GET

    def move(self, to):
        self.send_response(302)
        self.send_header("Content-Length", "0")
        self.send_header("Location", to)
        self.end_headers()

    def login(self, path, form):
        gh = self.server
        assert self.command == "POST" and self.headers["Accept"] == "application/json"
        whole = {"Iv23prueba": False, "Ov23prueba": True}[form["client_id"]]
        if path == "/login/device/code":
            assert form.get("scope") == ("repo" if whole else None)
            code = secrets.token_hex(20)
            gh.pending[code] = gh.waits
            return self.reply(200, {"device_code": code, "user_code": "ABCD-1234", "verification_uri": "https://github.com/login/device",
                                    "expires_in": 900, "interval": gh.interval})
        assert path == "/login/oauth/access_token"
        if form["grant_type"] == "refresh_token":
            if form["refresh_token"] not in gh.refresh:
                return self.reply(200, {"error": "bad_refresh_token", "error_description": "The refresh token passed is incorrect or expired."})
            gh.refresh.discard(form["refresh_token"])  # only works once
            return self.reply(200, gh.grant(whole))
        assert form["grant_type"] == "urn:ietf:params:oauth:grant-type:device_code"
        if form["device_code"] not in gh.pending:
            return self.reply(200, {"error": "incorrect_device_code"})
        if gh.deny:
            return self.reply(200, {"error": gh.deny})
        gh.pending[form["device_code"]] -= 1
        if gh.pending[form["device_code"]] >= 0:
            return self.reply(200, {"error": "authorization_pending", "error_description": "The \"request\" is pending\u2026"})
        self.reply(200, gh.grant(whole))

    def describe(self, r):
        return {"id": 9, "name": r.name.split("/")[1], "full_name": r.name, "private": r.private, "owner": {"login": "ana", "id": 5, "private": False},
                "description": "con \"comillas\", {llaves} y \\", "topics": ["a", "b"], "default_branch": r.branch,
                "permissions": {"admin": True, "pull": True}}

    def api(self, url, body):
        gh, accept = self.server, self.headers["Accept"]
        if url.path == "/user":
            return self.reply(200, {"login": "ana", "id": 5, "name": "Ana", "plan": {"name": "free", "login": "no"}})
        if url.path == "/user/repos" and self.command == "POST":
            q = json.loads(body)
            if not self.whole:
                return self.reply(403, {"message": "Resource not accessible by integration"})
            if "ana/" + q["name"] in gh.repos:
                return self.reply(422, {"message": "Repository creation failed.", "errors": [{"message": "name already exists on this account"}]})
            gh.repos["ana/" + q["name"]] = Repo("ana/" + q["name"], private=q["private"], granted=False)
            return self.reply(201, self.describe(gh.repos["ana/" + q["name"]]))
        if self.whole and url.path.startswith("/user/installations"):
            return self.reply(403, {"message": "You must authenticate with an access token authorized to a GitHub App"})
        m = re.fullmatch(r"/repos/[^/]+/resume(?:-3ds)?/issues(?:/(\d+)/comments)?", url.path)
        if m:
            assert self.command == "POST"
            q = json.loads(body.decode())
            assert len(q["body"]) <= 65536
            if not self.whole:
                return self.reply(403, {"message": "Resource not accessible by integration"})
            if m[1]:
                assert set(q) == {"body"}
                if int(m[1]) > len(gh.issues):
                    return self.reply(404, {"message": "Not Found"})
                gh.issues[int(m[1]) - 1].append(q["body"])
                return self.reply(201, {"id": 5, "user": {"login": "ana", "number": 77}, "body": q["body"]})
            assert set(q) == {"body", "title"}
            gh.issues.append([q["title"], q["body"]])
            return self.reply(201, {"id": 5, "user": {"login": "ana", "number": 77}, "labels": [{"number": 78}], "number": len(gh.issues), "title": q["title"], "body": q["body"]})
        m = re.fullmatch(r"/repos/([^/]+/[^/]+)", url.path)
        if m:
            repo = gh.repos.get(m[1])
            if repo and repo.name != m[1]:
                return self.reply(301, {"message": "Moved Permanently", "url": "https://api.github.com/repositories/9"})
            if not repo or not (repo.granted or self.whole):
                return self.reply(404, {"message": "Not Found"})
            return self.reply(200, self.describe(repo), chunk=True)
        if url.path == "/user/installations":
            n = [r for r in gh.repos.values() if r.granted]
            return self.reply(200, {"total_count": 1, "installations": [{"id": 77, "account": {"login": "ana", "id": 5}, "permissions": {"contents": "write"}}] if n else []})
        if url.path == "/user/installations/77/repositories":
            return self.reply(200, {"total_count": 1, "repositories": [
                self.describe(r) for r in gh.repos.values() if r.granted]}, chunk=True)
        if url.path == "/graphql" and self.command == "POST":
            return self.graphql(json.loads(body))
        m = re.fullmatch(r"/repos/([^/]+/[^/]+)/(commits|contents|git/blobs)/(.+)", url.path)
        repo = m and gh.repos.get(m[1])
        if not repo or not (repo.granted or self.whole):
            return self.reply(404, {"message": "Not Found"})
        if m[2] == "commits":
            assert self.command == "GET" and accept == "application/vnd.github.sha"
            if not repo.head:
                return self.reply(409, {"message": "Git Repository is empty."})
            if m[3] != repo.branch:
                return self.reply(422, {"message": f"No commit found for SHA: {m[3]}"})
            return self.reply(200, repo.head, "application/vnd.github.sha; charset=utf-8")
        if m[2] == "git/blobs":
            assert self.command == "GET" and accept == "application/vnd.github.raw+json"
            data = next((d for c in repo.commits.values() for d in c.values() if blob_sha(d) == m[3]), None)
            return self.reply(200, data, "application/vnd.github.raw+json; charset=utf-8") if data is not None else self.reply(404, {"message": "Not Found"})
        if self.command == "PUT":
            q = json.loads(body)
            files = dict(repo.files) if repo.head else {}
            if m[3] in files:
                return self.reply(422, {"message": "Invalid request.\n\n\"sha\" wasn't supplied."})
            files[m[3]] = base64.b64decode(q["content"], validate=True)
            return self.reply(201, {"content": {"path": m[3]}, "commit": {"sha": repo.add(files, q["message"])}})
        ref = parse_qs(url.query)["ref"][0]
        if accept == "application/vnd.github+json": # a folder
            inside = {p: d for p, d in repo.commits[ref].items() if p.startswith(m[3] + "/")}
            return self.reply(200, [{"name": p.split("/")[-1], "path": p, "sha": blob_sha(d), "size": len(d), "url": "https://x/" + p, "type": "file",
                                     "_links": {"self": "https://x/" + p, "git": "g"}} for p, d in sorted(inside.items())], chunk=True) if inside else \
                self.reply(404, {"message": "Not Found"})
        assert accept == "application/vnd.github.raw+json"
        data = repo.commits[ref].get(m[3]) if ref in repo.commits else None
        if data is None:
            return self.reply(404, {"message": "Not Found"})
        # A file with no zeros is text to GitHub, and it arrives converted to UTF-8 (seen on 2026-12-30).
        if b"\0" not in data:
            try: data.decode()
            except UnicodeDecodeError: data = data.decode("latin-1").encode()
        self.reply(200, data, "application/vnd.github.raw+json; charset=utf-8", chunk=len(data) > 20000)

    def graphql(self, q):
        gh = self.server
        assert q["query"] == QUERY and set(q) == {"query", "variables"}
        i = q["variables"]["i"]
        assert set(i) == {"branch", "message", "expectedHeadOid", "fileChanges"} and set(i["message"]) == {"headline"} and i["message"]["headline"]
        repo = gh.repos.get(i["branch"]["repositoryNameWithOwner"])
        bad = lambda kind, text: self.reply(200, {"data": {"createCommitOnBranch": None}, "errors": [
            {"type": kind, "path": ["createCommitOnBranch"], "locations": [{"line": 1, "column": 49}], "message": text}]})
        if not repo or not (repo.granted or self.whole):
            return bad("NOT_FOUND", "Could not resolve to a Repository")
        assert i["branch"]["branchName"] == repo.branch
        if i["expectedHeadOid"] != repo.head:
            return bad("STALE_DATA", f"Expected branch to point to \"{i['expectedHeadOid']}\" but it did not. Pull and try again.")
        files = dict(repo.files)
        change = i["fileChanges"]
        paths = [c["path"] for c in change["additions"] + change["deletions"]]
        assert paths and len(paths) == len(set(paths)), paths
        for c in change["deletions"]:
            assert c["path"] in files, "deleting something that does not exist is an error: " + c["path"]
            del files[c["path"]]
        for c in change["additions"]:
            files[c["path"]] = base64.b64decode(c["contents"], validate=True)
        self.reply(200, {"data": {"createCommitOnBranch": {"commit": {"oid": repo.add(files, i["message"]["headline"])}}}})

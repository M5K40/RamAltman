"""Minimal STARTTLS SMTP server; accepts password 'good'."""
import base64, socket, ssl, subprocess, sys, threading, os, tempfile
d = tempfile.mkdtemp(); c, k = d + "/c.pem", d + "/k.pem"
subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-keyout",k,"-out",c,
                "-subj","/CN=localhost","-addext","subjectAltName=DNS:localhost"], check=True, capture_output=True)
got = []
def serve(s):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(c, k)
    while True:
        conn, _ = s.accept()
        try:
            f = conn.makefile("rwb")
            def say(t): f.write((t + "\r\n").encode()); f.flush()
            say("220 hi")
            while line := f.readline().decode().rstrip("\r\n"):
                u = line.upper()
                if u.startswith("EHLO"): say("250-hi\r\n250-STARTTLS\r\n250 AUTH PLAIN")
                elif u == "STARTTLS":
                    say("220 go"); conn = ctx.wrap_socket(conn, server_side=True); f = conn.makefile("rwb")
                elif u.startswith("AUTH PLAIN"):
                    tok = line[11:]
                    if not tok: say("334 "); tok = f.readline().strip()
                    say("235 ok" if base64.b64decode(tok).split(b"\0")[-1] == b"good" else "535 no")
                elif u == "DATA":
                    say("354 go"); data = []
                    while (l := f.readline()) != b".\r\n": data.append(l)
                    got.append(b"".join(data)); say("250 ok")
                elif u == "QUIT": say("221 bye"); break
                else: say("250 ok")
        except Exception as e: print("server:", e, file=sys.stderr)
s = socket.create_server(("127.0.0.1", 0)); threading.Thread(target=serve, args=(s,), daemon=True).start()
port = str(s.getsockname()[1])
att = d + "/report.txt"; open(att, "w").write("attached text\n")
env = {k: v for k, v in os.environ.items() if "proxy" not in k.lower()}
def run(pw, ca): return subprocess.run(["/tmp/tm", port, pw, att, ca], capture_output=True, text=True, env=env)
ok = run("good", c); assert ok.returncode == 0, ok.stdout
m = got[-1].decode()
assert "Subject: Test report" in m and "To: <you@example.org>" in m and "body-line" in m and "report.txt" in m and "Date: " in m
bad = run("wrong", c); assert bad.returncode == 1; print("wrong password ->", bad.stdout.strip())
untrusted = run("good", "/etc/ssl/certs/ca-certificates.crt"); assert untrusted.returncode == 1; print("untrusted cert ->", untrusted.stdout.strip())
assert len(got) == 1
print("mail: all tests passed")

import concurrent.futures
import pathlib
import socket
import subprocess
import tempfile
import time

def start():
    global server, port
    server = subprocess.Popen(args, stdout=subprocess.PIPE, text=True)
    port = int(server.stdout.readline().strip().split(":")[-1])

def connect():
    return socket.create_connection(("127.0.0.1", port), timeout=5)

def request(lines):
    with connect() as s, s.makefile("rb") as r:
        s.sendall(("\n".join(lines) + "\n").encode())
        return [r.readline().decode().rstrip("\n") for _ in lines]

def worker(i):
    key = "user" + str(i)
    commands = [f"SET {key} {j}" for j in range(100)]
    assert request(commands + ["GET " + key]) == ["OK"] * 100 + ["VALUE 99"]

def stop():
    server.terminate()
    assert server.wait(timeout=5) == 0
    server.stdout.close()

with tempfile.TemporaryDirectory() as directory:
    path = pathlib.Path(directory) / "store"
    args = ["./pocketkv", "0", "100", str(path)]
    start()
    try:
        with connect() as s, s.makefile("rb") as r:
            s.sendall(b"SET fruit green ")
            s.sendall(b"apple\r\nGET fruit\n")
            assert r.readline() == b"OK\n" and r.readline() == b"VALUE green apple\n"
        with concurrent.futures.ThreadPoolExecutor(8) as pool:
            list(pool.map(worker, range(24)))
        assert request(["SET session demo", "EXPIRE session 1",
                        "SETEX keep 1 permanent", "PERSIST keep", "SAVE"]) == ["OK","1","OK","1","OK"]
        # No command may trigger lazy eviction during the idle interval.
        time.sleep(1.6)
        assert "background_expired=1" in request(["STATS"])[0].split()
        assert request(["GET session", "GET keep"]) == ["NIL", "VALUE permanent"]
        assert request(["SET adjust v", "EXPIRE adjust 120"]) == ["OK", "1"]
        value = r'one "two" \ three'
        assert request(["SET x " + value, "SETEX tmp 1 a", "SAVE"]) == ["OK"] * 3
        assert path.exists()
        server.kill()
        server.wait()
        server.stdout.close()
        time.sleep(1.1)
        start()
        assert request(["GET x", "GET tmp", "GET user23"]) == ["VALUE "+value, "NIL", "VALUE 99"]
        assert request(["GET keep", "TTL keep"]) == ["VALUE permanent", "-1"]
        assert 0 < int(request(["TTL adjust"])[0]) <= 120
        assert request(["SET shutdown saved"]) == ["OK"]
        stop()
        start()
        assert request(["GET shutdown"]) == ["VALUE saved"]
    finally:
        if server.poll() is None:
            stop()
    path.write_text("PKV1 1\n")
    assert subprocess.run(args, timeout=3, capture_output=True).returncode != 0
    print("TCP framing, concurrent clients, crash recovery, offline TTL, shutdown and invalid snapshot tests passed")

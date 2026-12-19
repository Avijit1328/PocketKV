"""Interactive loopback client. Type QUIT or press Ctrl-D to leave."""
import socket
import sys

port = int(sys.argv[1]) if len(sys.argv) > 1 else 6380
with socket.create_connection(("127.0.0.1", port)) as conn, conn.makefile("rb") as responses:
    while True:
        try:
            command = input("kv> ")
        except (EOFError, KeyboardInterrupt):
            break
        if command.upper() == "QUIT":
            break
        conn.sendall((command + "\n").encode())
        reply = responses.readline()
        if not reply:
            print("Server closed the connection. Reconnect to continue.")
            break
        print(reply.decode(errors="replace").rstrip("\n"))

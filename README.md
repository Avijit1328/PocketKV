# PocketKV

A C++17 in-memory key-value store for local development. It includes a loopback TCP server, a small Python console, an LRU cache, expiring keys and disk snapshots. It uses its own line protocol and does not require Redis.

## Run on Linux, macOS or WSL

Install a C++17 compiler, Make and Python 3. On macOS, install the Xcode command line tools. From the extracted PocketKV folder run

    make
    make test
    ./pocketkv

In a second terminal in the same folder run

    python3 client.py

Try these commands individually. UPDATE keeps the original expiration deadline.

    SET city New York
    GET city
    UPDATE city New Delhi
    GET city
    SETEX offer 60 active
    EXPIRE offer 120
    TTL offer
    PERSIST offer
    TTL offer
    STATS
    SAVE
    QUIT

Stop the server with Ctrl-C. Restart it in the same directory and check GET city. The response should be VALUE New Delhi. QUIT only exits the client.

## See eviction in action

Run a separate instance with room for two keys, then connect using python3 client.py 6381.

    ./pocketkv 6381 2 demo.snapshot

Send SET a apple, SET b banana, GET a and SET c cherry on separate lines. GET b returns NIL because reading a made b the least recently used key. STATS shows one eviction on a fresh run.

## Protocol

Each request and reply occupies one line. Use uppercase commands, space-separated arguments and LF or CRLF. Keys are single tokens up to 256 bytes. Values are nonempty and may contain spaces. Leading whitespace is removed. Requests are limited to 8192 bytes before the newline.

| Command | Result |
| --- | --- |
| SET key value | OK, creates or replaces a key and clears its TTL |
| SETEX key seconds value | OK, sets a 1–31536000 second lifetime |
| EXPIRE key seconds | Assign or replace a lifetime of 1–31536000 seconds without changing the value. Returns 1 on success or 0 if absent |
| PERSIST key | Remove a deadline without changing the value. Returns 1 if removed or 0 for a missing or permanent key |
| UPDATE key value | OK or NIL if missing |
| GET key | VALUE followed by the value, or NIL |
| DELETE key | 1 if removed, 0 if missing |
| TTL key | Seconds remaining rounded up, -1 if permanent, -2 if absent |
| STATS | Key count, GET hits and misses, evictions, total expirations and the background_expired subset |
| PING | PONG |
| SAVE | OK after snapshot replacement, or ERR on failure |

## Design and trade-offs

- src/store.hpp holds a hash table for average constant-time lookup and a doubly linked list for constant-time recency changes. GET and successful writes refresh recency. TTL and STATS do not.
- An ordered set indexes absolute expiration times. Inserting or removing an expiring key costs O(log n). Commands purge overdue keys before eviction. While idle, the main server thread checks for expired keys every 100 ms. Scheduling and lock contention can delay cleanup. The command path independently checks deadlines so expired values cannot be read between sweeps. EXPIRE and PERSIST preserve LRU order.
- src/server.cpp starts eight workers. Each handles one connection at a time, with a 60-second idle timeout. One mutex serializes commands including SAVE. A large snapshot can pause other clients.
- The default capacity is 10,000 keys, not a byte limit. The server accepts optional arguments in order, port, capacity and snapshot path. Port 0 selects a free local port.
- SAVE and clean SIGINT/SIGTERM shutdown write a temporary file and rename it over the snapshot. Recovery preserves recency and deadlines, including time spent offline. Counters reset. A process crash can lose writes after the last SAVE. No write-ahead log or power-loss durability guarantee is provided.
- Use a trusted local directory. Snapshots are plain text. The server listens only on 127.0.0.1 and has no authentication or encryption. Use sample data only.

## Verification

Run make test for 46 deterministic store checks and live TCP tests covering 24 client sessions with up to eight concurrent connections, split and pipelined requests, restart after forced termination, idle expiration, TTL changes across restarts, expiration while offline, graceful shutdown and rejection of an incomplete snapshot.

Run make bench for 500,000 single-threaded in-process commands over 10,000 preloaded keys, with 80% GET and 20% SET. The timing includes command construction and parsing. It excludes TCP, disk writes and the preload. Compare runs on the same machine. Use make clean to remove compiled executables without deleting snapshots.

#include "store.hpp"
#include <fcntl.h>
#include <arpa/inet.h>
#include <atomic>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

static std::atomic<bool> stopping{false};
static_assert(std::atomic<bool>::is_always_lock_free);
static void stop(int) { stopping.store(true); }

static bool send_line(int fd, std::string reply) {
    reply += '\n';
    size_t offset = 0;
    while (offset < reply.size()) {
        auto n = send(fd, reply.data() + offset, reply.size() - offset, 0);
        if (n <= 0) return false;
        offset += n;
    }
    return true;
}

static void serve(int fd, Store& db, const std::string& file) {
    timeval timeout{2, 0};
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
    std::string line;
    char bytes[4096];
    int idle = 0;
    while (!stopping) {
        pollfd p{fd, POLLIN, 0};
        auto ready = poll(&p, 1, 200);
        if (ready < 0) return;
        if (!ready) {
            if (++idle >= 300) return;
            continue;
        }
        idle = 0;
        auto n = recv(fd, bytes, sizeof bytes, 0);
        if (n <= 0) return;
        for (int i = 0; i < n; ++i) {
            if (bytes[i] == '\n') {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!send_line(fd, db.run(line, file))) return;
                line.clear();
            } else {
                line += bytes[i];
                if (line.size() > 8193) {
                    send_line(fd, "ERR line too long");
                    return;
                }
            }
        }
    }
}

static int number(const std::string& s, int max) {
    size_t used;
    int n = std::stoi(s, &used);
    if (used != s.size() || n < 0 || n > max) throw std::invalid_argument("invalid argument");
    return n;
}

int main(int argc, char** argv) try {
    if (argc > 4) throw std::invalid_argument("usage: pocketkv [port [capacity [snapshot]]]");
    int port = argc > 1 ? number(argv[1], 65535) : 6380;
    Store db(argc > 2 ? number(argv[2], 10000000) : 10000);
    std::string file = argc > 3 ? argv[3] : "pocketkv.snapshot";
    int lock = open((file + ".lock").c_str(), O_CREAT | O_RDWR, 0600);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB))
        throw std::runtime_error("cannot lock snapshot; check directory or running server");
    if (std::filesystem::exists(file)) db.restore(file);
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    int yes = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof addr;
    if (bind(listener, reinterpret_cast<sockaddr*>(&addr), len) ||
        listen(listener, 32) || getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &len) ||
        fcntl(listener, F_SETFL, O_NONBLOCK) < 0)
        throw std::runtime_error("cannot open local listener");
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGINT, stop);
    std::signal(SIGTERM, stop);
    std::cout << "Listening on 127.0.0.1:" << ntohs(addr.sin_port) << std::endl;
    std::vector<std::thread> workers;
    for (int i = 0; i < 8; ++i) {
        workers.emplace_back([&] {
            while (!stopping) {
                pollfd p{listener, POLLIN, 0};
                if (poll(&p, 1, 200) <= 0) continue;
                int fd = accept(listener, nullptr, nullptr);
                if (fd < 0) continue;
                fcntl(fd, F_SETFL, 0);
                serve(fd, db, file);
                close(fd);
            }
        });
    }
    // Use the main thread for idle cleanup, leaving all workers for clients.
    while (!stopping) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        db.sweep();
    }
    for (auto& worker : workers) worker.join();
    close(listener);
    if (db.run("SAVE", file) != "OK") throw std::runtime_error("shutdown snapshot failed");
    close(lock);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}

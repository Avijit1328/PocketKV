#pragma once
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iomanip>
#include <list>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <utility>

class Store {
    using Time = std::int64_t;
    using Order = std::list<std::string>;
    struct Entry {
        std::string value;
        Time expires;
        Order::iterator position;
    };
    const size_t capacity;
    std::function<Time()> clock;
    Order recent; // Most recently accessed key first.
    std::unordered_map<std::string, Entry> data;
    std::set<std::pair<Time, std::string>> deadlines;
    std::mutex mutex;
    size_t hits = 0, misses = 0, evictions = 0, expired = 0;

    void remove(const std::string& key) {
        auto it = data.find(key);
        auto& e = it->second;
        if (e.expires) deadlines.erase({e.expires, key});
        recent.erase(e.position);
        data.erase(it);
    }

    size_t background_expired = 0;

    void purge(Time now) {
        while (!deadlines.empty() && deadlines.begin()->first <= now) {
            auto key = deadlines.begin()->second;
            remove(key);
            ++expired;
        }
    }

    void put(const std::string& key, std::string value, Time expires) {
        if (data.count(key)) remove(key);
        if (data.size() == capacity) {
            remove(recent.back());
            ++evictions;
        }
        recent.push_front(key);
        data.emplace(key, Entry{std::move(value), expires, recent.begin()});
        if (expires) deadlines.emplace(expires, key);
    }

    // Caller holds the store lock so the snapshot represents one instant.
    bool save(const std::string& path) {
        if (path.empty()) return false;
        auto tmp = path + ".tmp";
        std::ofstream out(tmp);
        out << "PKV1 " << data.size() << '\n';
        for (auto it = recent.rbegin(); it != recent.rend(); ++it) {
            const auto& e = data.at(*it);
            out << e.expires << ' ' << std::quoted(*it) << ' '
                << std::quoted(e.value) << '\n';
        }
        out.close();
        return out && std::rename(tmp.c_str(), path.c_str()) == 0;
    }

public:
    static Time millis() {
        using namespace std::chrono;
        return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    }
    explicit Store(size_t limit, std::function<Time()> now = millis)
        : capacity(limit), clock(std::move(now)) {
        if (!limit) throw std::invalid_argument("capacity must be positive");
    }

    // The server calls this independently of client requests.
    size_t sweep() {
        std::lock_guard<std::mutex> lock(mutex);
        const auto before = expired;
        purge(clock());
        background_expired += expired - before;
        return expired - before;
    }

    // Call once during startup, before accepting connections.
    void restore(const std::string& path) {
        std::ifstream in(path);
        std::string magic, key, value;
        size_t count;
        if (!(in >> magic >> count) || magic != "PKV1" || count > capacity)
            throw std::runtime_error("invalid snapshot or insufficient capacity");
        auto now = clock();
        for (size_t i = 0; i < count; ++i) {
            Time end;
            if (!(in >> end >> std::quoted(key) >> std::quoted(value)) ||
                key.empty() || data.count(key) || end < 0)
                throw std::runtime_error("invalid snapshot entry");
            if (!end || end > now) put(key, value, end);
        }
        if (in >> magic) throw std::runtime_error("unexpected snapshot data");
    }

    std::string run(const std::string& line, const std::string& path = "") {
        if (line.size() > 8192 || line.find_first_of("\r\n") != std::string::npos)
            return "ERR invalid line";
        std::istringstream input(line);
        std::string op, key, extra;
        input >> op;
        std::lock_guard<std::mutex> lock(mutex);
        const auto now = clock();
        purge(now);
        if (op == "SAVE" || op == "STATS" || op == "PING") {
            if (input >> extra) return "ERR unexpected argument";
            if (op == "PING") return "PONG";
            if (op == "SAVE") return save(path) ? "OK" : "ERR snapshot failed";
            std::ostringstream out;
            out << "keys=" << data.size() << " hits=" << hits << " misses=" << misses
                << " evictions=" << evictions << " expired=" << expired
                << " background_expired=" << background_expired;
            return out.str();
        }
        if (!(input >> key) || key.size() > 256) return "ERR expected key";
        auto it = data.find(key);
        if (op == "EXPIRE" || op == "PERSIST") {
            Time seconds = 0;
            if (op == "EXPIRE" && (!(input >> seconds) || seconds < 1 || seconds > 31536000))
                return "ERR TTL must be 1..31536000 seconds";
            if (input >> extra) return "ERR unexpected argument";
            if (it == data.end()) return "0";
            auto& entry = it->second;
            if (!seconds && !entry.expires) return "0";
            // Updating a deadline must not promote the key in the LRU list.
            const Time next = seconds ? now + seconds * 1000 : 0;
            if (next != entry.expires) {
                if (next) deadlines.emplace(next, key);
                if (entry.expires) deadlines.erase({entry.expires, key});
                entry.expires = next;
            }
            return "1";
        }
        if (op == "SET" || op == "UPDATE" || op == "SETEX") {
            Time end = 0;
            if (op == "SETEX") {
                Time seconds;
                if (!(input >> seconds) || seconds < 1 || seconds > 31536000 ||
                    (input.peek() != ' ' && input.peek() != '\t'))
                    return "ERR TTL must be 1..31536000 seconds";
                end = now + seconds * 1000;
            }
            std::string value;
            if (!std::getline(input >> std::ws, value)) return "ERR expected value";
            if (op == "UPDATE") {
                if (it == data.end()) return "NIL";
                end = it->second.expires;
            }
            put(key, value, end);
            return "OK";
        }
        if (input >> extra) return "ERR unexpected argument";
        if (op == "GET") {
            if (it == data.end()) { ++misses; return "NIL"; }
            ++hits;
            recent.splice(recent.begin(), recent, it->second.position);
            return "VALUE " + it->second.value;
        }
        if (op == "DELETE") {
            if (it == data.end()) return "0";
            remove(key);
            return "1";
        }
        if (op == "TTL") {
            if (it == data.end()) return "-2";
            auto end = it->second.expires;
            return end ? std::to_string((end - now + 999) / 1000) : "-1";
        }
        return "ERR unknown command";
    }
};

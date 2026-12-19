#include "store.hpp"
#include <iostream>

int main() {
    std::int64_t now = 10000;
    Store db(2, [&]{return now;});
    int checks = 0;
    auto check = [&](std::string cmd, std::string expected) {
        auto actual = db.run(cmd);
        if (actual != expected) throw std::runtime_error(cmd + " returned " + actual);
        ++checks;
    };
    check("PING","PONG");
    check("SET a hello world","OK");
    check("SET b two","OK");
    check("GET a","VALUE hello world");
    check("SET c three","OK");
    check("GET b","NIL");
    check("UPDATE b missing","NIL");
    check("SETEX a 2 short","OK");
    check("UPDATE a changed","OK");
    now += 1001;
    check("TTL a","1");
    check("GET a","VALUE changed");
    now += 999;
    check("SET d four","OK");
    check("GET c","VALUE three");
    check("TTL a","-2");
    check("STATS","keys=2 hits=3 misses=1 evictions=1 expired=1 background_expired=0");
    check("DELETE d","1");
    check("DELETE d","0");
    check("SETEX c 2 temp","OK");
    check("SET c long","OK");
    now += 3000;
    check("TTL c","-1");
    check("GET c","VALUE long");
    check("SETEX x -1 invalid","ERR TTL must be 1..31536000 seconds");
    check("SETEX x 1x invalid","ERR TTL must be 1..31536000 seconds");
    check("SET key","ERR expected value");
    check("GET c extra","ERR unexpected argument");
    check("EXPIRE missing 5","0");
    check("PERSIST missing","0");
    check("PERSIST c","0");
    check("EXPIRE c 0","ERR TTL must be 1..31536000 seconds");
    check("EXPIRE c 31536001","ERR TTL must be 1..31536000 seconds");
    check("EXPIRE c 2 extra","ERR unexpected argument");
    check("EXPIRE c 2","1");
    check("EXPIRE c 5","1");
    now += 2000;
    check("TTL c","3");
    check("GET c","VALUE long");
    check("PERSIST c","1");
    check("PERSIST c","0");
    now += 3000;
    check("TTL c","-1");
    check("SET b second","OK");
    check("EXPIRE c 1","1");
    check("SET a third","OK");
    check("GET c","NIL");
    check("EXPIRE b 1","1");
    check("EXPIRE a 1","1");
    now += 1000;
    if (db.sweep() != 2 || db.sweep() != 0) throw std::runtime_error("idle sweep failed");
    ++checks;
    check("STATS","keys=0 hits=5 misses=2 evictions=2 expired=3 background_expired=2");
    std::cout << checks << " unit checks passed\n";
}

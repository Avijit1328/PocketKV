#include "store.hpp"
#include <iostream>
int main() {
    Store db(10000);
    for (int i = 0; i < 10000; ++i) db.run("SET k" + std::to_string(i) + " initial");
    constexpr int count = 500000;
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < count; ++i) {
        auto key = "k" + std::to_string((i * 7919LL) % 10000);
        auto result = db.run(i % 5 ? "GET " + key : "SET " + key + " updated");
        if (result == "NIL" || result.rfind("ERR", 0) == 0) return 1;
    }
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    std::cout << count << " in-process commands, 80% GET / 20% SET, "
              << static_cast<long>(count/seconds) << " commands/sec\n";
}

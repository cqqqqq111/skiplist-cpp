#include "../include/sharded_skiplist.h"
#include <iostream>
#include <cassert>

using namespace kvstore;

int main() {
    Config cfg;
    cfg.max_level = 8;
    ShardedSkipList<int, std::string> sh(8, cfg);

    // basic insert/get
    for (int i = 0; i < 1000; ++i) {
        bool ok = sh.insert(i, "v" + std::to_string(i));
        assert(ok);
    }
    std::string val;
    for (int i = 0; i < 1000; ++i) {
        bool got = sh.get(i, val);
        assert(got);
        assert(val == "v" + std::to_string(i));
    }

    // remove some
    for (int i = 0; i < 500; ++i) {
        bool rem = sh.remove(i);
        assert(rem);
    }
    for (int i = 0; i < 500; ++i) {
        bool got = sh.get(i, val);
        assert(!got);
    }

    std::cout << "Sharded unit test passed" << std::endl;
    return 0;
}

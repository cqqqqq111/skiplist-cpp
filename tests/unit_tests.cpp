#include "../include/skiplist.h"
#include <cassert>
#include <iostream>

using namespace kvstore;

int main() {
    Config config;
    config.data_file = "./store/unit_test_dump";
    SkipList<int, std::string> sl(config);

    // insert
    assert(sl.insert(1, "one"));
    assert(sl.insert(2, "two"));
    assert(!sl.insert(2, "two-updated")); // duplicate — lock-free 版本会更新值

    // get
    std::string v;
    assert(sl.get(1, v) && v == "one");
    assert(sl.get(2, v) && v == "two-updated"); // 重复插入会原地更新值
    assert(!sl.get(3, v));

    // remove
    assert(sl.remove(2));
    assert(!sl.get(2, v));

    // persistence
    assert(sl.dump_to_file());
    SkipList<int, std::string> sl2(config);
    auto res = sl2.load_from_file();
    assert(res.ok);

    // verify loaded content
    std::string v2;
    assert(sl2.get(1, v2) && v2 == "one");

    std::cout << "unit tests passed\n";
    return 0;
}

#pragma once

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace kurobridge::purebe::test {

inline void fail(std::string_view expr, const char* file, int line) {
    std::cerr << "[FAIL] " << file << ":" << line << " 断言失败: " << expr << "\n";
    std::exit(1);
}

} // namespace kurobridge::purebe::test

#define PUREBE_ASSERT(expr)                                                                        \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            ::kurobridge::purebe::test::fail(#expr, __FILE__, __LINE__);                           \
        }                                                                                          \
    } while (false)

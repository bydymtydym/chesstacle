#include "output.hpp"
#include <iostream>
#include <mutex>

namespace {
std::mutex g_mutex;
}

void out_line(const std::string& s) {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::cout << s << '\n' << std::flush;
}

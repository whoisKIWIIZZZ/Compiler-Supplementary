/* 未实现功能的占位. TODO() 抛出 NotImplemented, 提示哪一块还没写. */
#pragma once

#include <stdexcept>
#include <string>

struct NotImplemented : std::logic_error {
    explicit NotImplemented(const std::string& what)
        : std::logic_error("not implemented yet: " + what) {}
};

[[noreturn]] inline void TODO(const std::string& what) {
    throw NotImplemented(what);
}

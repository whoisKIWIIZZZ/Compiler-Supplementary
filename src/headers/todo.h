//这个太高级了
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

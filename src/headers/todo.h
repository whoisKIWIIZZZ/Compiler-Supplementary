/* 未实现功能的占位. throw_not_implemented 抛出 NotImplemented, 提示哪一块还没写. */
#pragma once

#include <stdexcept>
#include <string>

/*  未实现功能的占位异常.
    feature_name 填未实现的部分名, 构造出的消息形如 not implemented yet: parse. */
struct NotImplemented : std::logic_error {
    explicit NotImplemented(const std::string& feature_name)
        : std::logic_error("not implemented yet: " + feature_name) {}
};

/* 标记某块功能还没实现, 直接抛出 NotImplemented. 遇到就中止, 不返回. */
[[noreturn]] inline void throw_not_implemented(const std::string& feature_name) {
    throw NotImplemented(feature_name);
}

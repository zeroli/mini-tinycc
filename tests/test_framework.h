// test_framework.h —— 一个极简的单元测试框架
//
// 为了让项目不依赖任何第三方库（与 tcc 一样“自给自足”），这里实现了一个
// 类似 GoogleTest 的迷你框架：
//   TEST(套件名, 用例名) { ... }   定义一个测试用例（自动注册）
//   EXPECT_TRUE / EXPECT_EQ / EXPECT_NE / EXPECT_THROW   断言宏
// 断言失败时只记录错误并继续执行，最终由 test_main.cpp 汇总结果。
#pragma once

#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace testfw {

struct TestCase {
    std::string suite;
    std::string name;
    std::function<void()> fn;
};

// 全局测试用例注册表
inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> cases;
    return cases;
}

// 当前用例的失败次数
inline int& currentFailures() {
    static int n = 0;
    return n;
}

struct Registrar {
    Registrar(const char* suite, const char* name, std::function<void()> fn) {
        registry().push_back({suite, name, std::move(fn)});
    }
};

inline void reportFailure(const char* file, int line, const std::string& msg) {
    ++currentFailures();
    std::cerr << "  [失败] " << file << ":" << line << ": " << msg << "\n";
}

template <typename T>
std::string toStr(const T& v) {
    std::ostringstream os;
    os << v;
    return os.str();
}

} // namespace testfw

#define TEST(suite, name)                                                        \
    static void suite##_##name##_impl();                                         \
    static ::testfw::Registrar suite##_##name##_reg(#suite, #name,               \
                                                    suite##_##name##_impl);      \
    static void suite##_##name##_impl()

#define EXPECT_TRUE(cond)                                                        \
    do {                                                                         \
        if (!(cond))                                                             \
            ::testfw::reportFailure(__FILE__, __LINE__, "期望为真: " #cond);     \
    } while (0)

#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))

#define EXPECT_EQ(a, b)                                                          \
    do {                                                                         \
        auto _va = (a);                                                          \
        auto _vb = (b);                                                          \
        if (!(_va == _vb))                                                       \
            ::testfw::reportFailure(__FILE__, __LINE__,                          \
                                    std::string("期望相等: " #a " == " #b        \
                                                "，实际为 ") +                   \
                                        ::testfw::toStr(_va) + " 与 " +          \
                                        ::testfw::toStr(_vb));                   \
    } while (0)

#define EXPECT_NE(a, b)                                                          \
    do {                                                                         \
        if ((a) == (b))                                                          \
            ::testfw::reportFailure(__FILE__, __LINE__,                          \
                                    "期望不相等: " #a " != " #b);                \
    } while (0)

#define EXPECT_THROW(stmt, ExType)                                               \
    do {                                                                         \
        bool _caught = false;                                                    \
        try {                                                                    \
            stmt;                                                                \
        } catch (const ExType&) {                                                \
            _caught = true;                                                      \
        } catch (...) {                                                          \
        }                                                                        \
        if (!_caught)                                                            \
            ::testfw::reportFailure(__FILE__, __LINE__,                          \
                                    "期望抛出异常 " #ExType ": " #stmt);         \
    } while (0)

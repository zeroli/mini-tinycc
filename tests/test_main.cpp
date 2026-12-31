// test_main.cpp —— 运行全部已注册的测试用例
// 用法: unit_tests [过滤子串]   只运行 "套件.用例" 中包含该子串的测试
#include <exception>
#include <iostream>

#include "test_framework.h"

#ifdef _WIN32
#include <windows.h>
#endif

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8); // 让控制台正确显示中文
#endif
    std::string filter = argc > 1 ? argv[1] : "";
    int passed = 0, failed = 0;
    for (auto& tc : testfw::registry()) {
        std::string full = tc.suite + "." + tc.name;
        if (!filter.empty() && full.find(filter) == std::string::npos) continue;
        testfw::currentFailures() = 0;
        try {
            tc.fn();
        } catch (const std::exception& e) {
            testfw::reportFailure(__FILE__, __LINE__,
                                  std::string("未捕获的异常: ") + e.what());
        } catch (...) {
            testfw::reportFailure(__FILE__, __LINE__, "未捕获的未知异常");
        }
        if (testfw::currentFailures() == 0) {
            ++passed;
        } else {
            ++failed;
            std::cerr << "[失败] " << full << "\n";
        }
    }
    std::cout << "测试结果: 通过 " << passed << " 个, 失败 " << failed << " 个\n";
    return failed == 0 ? 0 : 1;
}

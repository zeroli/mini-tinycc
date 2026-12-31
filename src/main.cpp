// main.cpp —— 命令行驱动程序入口（对应 tcc 的 tcc.c）
// 真正的逻辑在 driver.cpp 中，便于单元测试。
#include <iostream>
#include <string>
#include <vector>

#include "driver.h"

#ifdef _WIN32
#include <windows.h>
#endif

int main(int argc, char** argv) {
#ifdef _WIN32
    // 诊断信息与源文件都是 UTF-8，让控制台按 UTF-8 显示中文
    SetConsoleOutputCP(CP_UTF8);
#endif
    std::vector<std::string> args(argv + 1, argv + argc);
    int rc = mtcc::runDriver(args, std::cout, std::cerr);
    std::cout.flush();
    return rc;
}

// driver.h —— 命令行驱动（对应 tcc 的 tcc.c 与 libtcc.c 中的 tcc_parse_args）
//
// 把"解析命令行 → 调用 Compiler → 打印诊断"放在核心库里，而不是直接写在 main.cpp 中，
// 这样单元测试可以直接调用 runDriver()，不必启动子进程。
#pragma once

#include <iosfwd>
#include <string>
#include <vector>

#include "diag.h"

namespace mtcc {

enum class DriverMode { None, Run, Preprocess, Help, Version };

struct DriverOptions {
    DriverMode mode = DriverMode::None;
    std::vector<std::string> includePaths; // -I
    std::vector<std::string> defines;      // -D
    std::vector<std::string> undefs;       // -U
    std::string input;                     // 源文件
    std::string output;                    // -o（仅 -E 时使用；空表示标准输出）
    std::vector<std::string> programArgs;  // -run 时源文件之后的参数，原样传给 main
    bool foldConstants = true;             // -O0 关闭常量折叠，便于观察生成的代码
};

// 解析参数（不含 argv[0]）。参数错误时抛出 CompileError。
DriverOptions parseArgs(const std::vector<std::string>& args);

// 把错误格式化成类似 GCC/Clang 的样子：
//   a.c:3:9: 错误: 缺少表达式
//       3 | int x = ;
//         |         ^
// lineText 为出错行的原文；为空时只输出第一行。
std::string formatDiagnostic(const CompileError& e, const std::string& lineText);

// 执行整个命令行流程，返回进程退出码。
// 编译器自身的输出（-E 结果、帮助、诊断）写到 out / err；被运行程序的输出直接写到标准输出。
int runDriver(const std::vector<std::string>& args, std::ostream& out, std::ostream& err);

// 帮助文本
std::string usageText();

} // namespace mtcc

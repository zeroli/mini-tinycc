// test_util.h —— 端到端测试的辅助函数
#pragma once

#include <string>

#include "compiler.h"

// 编译 C 源码并运行其中的 main，返回 main 的返回值
inline int runC(const std::string& src, bool fold = true) {
    mtcc::Compiler c;
    c.setConstFolding(fold);
    c.compileString(src, "test.c");
    return c.run();
}

// 编译或链接应当失败：返回错误信息（不含位置）；若成功则返回空串
inline std::string compileError(const std::string& src) {
    try {
        mtcc::Compiler c;
        c.compileString(src, "test.c");
        c.relocate();
    } catch (const mtcc::CompileError& e) {
        return e.message();
    }
    return "";
}

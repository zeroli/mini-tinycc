// diag.h —— 源码位置与诊断信息
//
// tcc 遇到错误时调用 tcc_error()，内部用 longjmp 跳回 tcc_compile()。
// 我们用 C++ 异常 CompileError 来实现同样的“一出错就整体退出”的效果。
#pragma once

#include <memory>
#include <stdexcept>
#include <string>

namespace mtcc {

// 源码中的一个位置。文件名用 shared_ptr 共享，避免每个 token 都复制一份字符串。
struct SourceLoc {
    std::shared_ptr<const std::string> file;
    int line = 0; // 从 1 开始
    int col = 0;  // 从 1 开始

    // 形如 "a.c:3:5"；没有位置信息时返回空串
    std::string str() const;
};

// 编译错误。what() 返回带位置的完整信息，message() 返回不含位置的原始信息。
class CompileError : public std::runtime_error {
public:
    CompileError(const SourceLoc& loc, const std::string& msg);

    const SourceLoc& loc() const { return loc_; }
    const std::string& message() const { return msg_; }

private:
    SourceLoc loc_;
    std::string msg_;
};

// 在指定位置报告错误（抛出 CompileError，不会返回）
[[noreturn]] void errorAt(const SourceLoc& loc, const std::string& msg);

// 没有具体位置的错误，例如“找不到文件”“未定义符号”
[[noreturn]] void fatalError(const std::string& msg);

} // namespace mtcc

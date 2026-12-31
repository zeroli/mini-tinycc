// source.h —— 源文件
//
// tcc 用 BufferedFile 一边读文件一边分析；为简单起见，我们一次性把整个
// 文件读入内存（现代机器上这几乎没有代价），词法分析器直接在字符串上工作。
#pragma once

#include <memory>
#include <string>

namespace mtcc {

struct SourceFile {
    std::shared_ptr<const std::string> name; // 文件名（用于诊断信息）
    std::string text;                        // 文件全部内容

    // 返回第 line 行（从 1 开始）的文本，不含换行符；越界时返回空串
    std::string lineText(int line) const;
};

// 由内存中的字符串构造源文件（libtcc 的 tcc_compile_string 就是这种情况）
std::shared_ptr<SourceFile> makeSourceFromString(const std::string& text,
                                                 const std::string& name = "<string>");

// 从磁盘读取源文件，失败时抛出 CompileError
std::shared_ptr<SourceFile> loadSourceFile(const std::string& path);

// 判断文件是否存在且可读
bool fileExists(const std::string& path);

} // namespace mtcc

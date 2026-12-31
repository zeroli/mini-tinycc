// compiler.h —— 编译器对外接口（对应 libtcc.h / libtcc.c）
//
// 用法与 libtcc 非常相似：
//   Compiler c;                       // tcc_new()
//   c.compileString("int main(){...}"); // tcc_compile_string()
//   int r = c.run();                  // tcc_run()
#pragma once

#include <memory>
#include <string>

#include "codegen.h"
#include "linker.h"
#include "source.h"

namespace mtcc {

class Compiler {
public:
    Compiler();

    // 编译一段内存中的源代码；出错时抛出 CompileError
    void compileString(const std::string& code, const std::string& filename = "<string>");
    // 编译一个源文件
    void compileFile(const std::string& path);

    // 完成链接并把代码装入可执行内存（tcc_relocate）
    void relocate();
    // 让被编译的程序可以使用宿主中的函数/变量（tcc_add_symbol），须在 relocate 之前调用
    void addSymbol(const std::string& name, const void* addr) { linker_.defineAbsolute(name, addr); }
    // 加载动态库，程序中未定义的函数也会到其中查找（tcc_add_library）；失败返回 false
    bool addLibrary(const std::string& name) { return linker_.addLibrary(name); }
    // 取得符号地址（tcc_get_symbol），需先 relocate
    void* getSymbol(const std::string& name);
    // 调用 main(argc, argv) 并返回其返回值（tcc_run）
    int run(int argc = 0, char** argv = nullptr);

    Linker& linker() { return linker_; }
    // 开关常量折叠（默认开启）
    void setConstFolding(bool on) { gen_.foldConstants = on; }

private:
    void compileSource(const std::shared_ptr<SourceFile>& file);

    Linker linker_;
    CodeGen gen_;
};

} // namespace mtcc

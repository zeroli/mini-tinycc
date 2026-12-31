#include "compiler.h"

#include "lexer.h"
#include "parser.h"

namespace mtcc {

Compiler::Compiler() : gen_(linker_) {}

void Compiler::compileSource(const std::shared_ptr<SourceFile>& file) {
    if (linker_.relocated()) fatalError("已经完成重定位，不能再编译新的代码");
    gen_.reset();
    Lexer lexer(file);
    Parser parser(lexer, gen_);
    parser.parseTranslationUnit();
}

void Compiler::compileString(const std::string& code, const std::string& filename) {
    compileSource(makeSourceFromString(code, filename));
}

void Compiler::compileFile(const std::string& path) { compileSource(loadSourceFile(path)); }

void Compiler::relocate() { linker_.relocate(); }

void* Compiler::getSymbol(const std::string& name) {
    relocate();
    return linker_.symbolAddress(name);
}

int Compiler::run(int argc, char** argv) {
    void* p = getSymbol("main");
    if (!p) fatalError("找不到 main 函数");
    using MainFn = int (*)(int, char**);
    return reinterpret_cast<MainFn>(p)(argc, argv);
}

} // namespace mtcc

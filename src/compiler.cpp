#include "compiler.h"

#include "lexer.h"
#include "parser.h"

namespace mtcc {

Compiler::Compiler() : gen_(linker_) {}

void Compiler::setupPreprocessor(Preprocessor& pp) const {
    for (const std::string& d : includePaths_) pp.addIncludePath(d);
#ifdef MINITCC_INCLUDE_DIR
    // 随编译器发布的头文件（tcc 同样自带 include/ 目录：stdarg.h、stddef.h……）
    pp.addIncludePath(MINITCC_INCLUDE_DIR);
#endif
    for (const std::string& d : defines_) pp.defineFromSpec(d);
    for (const std::string& u : undefs_) pp.undef(u);
}

void Compiler::compileSource(const std::shared_ptr<SourceFile>& file) {
    if (linker_.relocated()) fatalError("已经完成重定位，不能再编译新的代码");
    gen_.reset();
    Preprocessor pp(file);
    setupPreprocessor(pp);
    Parser parser(pp, gen_);
    parser.parseTranslationUnit();
}

void Compiler::compileString(const std::string& code, const std::string& filename) {
    compileSource(makeSourceFromString(code, filename));
}

void Compiler::compileFile(const std::string& path) { compileSource(loadSourceFile(path)); }

std::string Compiler::preprocessString(const std::string& code, const std::string& filename) {
    Preprocessor pp(makeSourceFromString(code, filename));
    setupPreprocessor(pp);
    return pp.preprocessToString();
}

std::string Compiler::preprocessFile(const std::string& path) {
    Preprocessor pp(loadSourceFile(path));
    setupPreprocessor(pp);
    return pp.preprocessToString();
}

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

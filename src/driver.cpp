#include "driver.h"

#include <fstream>
#include <ostream>

#include "compiler.h"
#include "source.h"
#include "version.h"

namespace mtcc {

std::string usageText() {
    return std::string(versionString()) +
           "\n"
           "用法:\n"
           "  minitcc [选项] -run file.c [程序参数...]   编译并直接运行 file.c 的 main\n"
           "  minitcc [选项] -E file.c [-o out.i]       只做预处理，输出结果\n"
           "\n"
           "选项:\n"
           "  -I dir      添加头文件搜索路径\n"
           "  -D name[=value]  定义宏\n"
           "  -U name     取消宏定义\n"
           "  -O0         关闭常量折叠（便于观察生成的代码）\n"
           "  -v          显示版本\n"
           "  -h          显示本帮助\n";
}

// 取得 "-Ifoo" 或 "-I foo" 形式选项的值
static std::string optionValue(const std::vector<std::string>& args, size_t& i, const std::string& opt) {
    if (args[i].size() > opt.size()) return args[i].substr(opt.size());
    if (i + 1 >= args.size()) fatalError("选项 " + opt + " 后面需要一个参数");
    return args[++i];
}

DriverOptions parseArgs(const std::vector<std::string>& args) {
    DriverOptions o;
    auto setMode = [&](DriverMode m) {
        if (o.mode != DriverMode::None && o.mode != m) fatalError("-run 与 -E 不能同时使用");
        o.mode = m;
    };
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "-run") setMode(DriverMode::Run);
        else if (a == "-E") setMode(DriverMode::Preprocess);
        else if (a == "-h" || a == "--help") return DriverOptions{DriverMode::Help, {}, {}, {}, {}, {}, {}, true};
        else if (a == "-v" || a == "--version") return DriverOptions{DriverMode::Version, {}, {}, {}, {}, {}, {}, true};
        else if (a == "-O0") o.foldConstants = false;
        else if (a.compare(0, 2, "-I") == 0) o.includePaths.push_back(optionValue(args, i, "-I"));
        else if (a.compare(0, 2, "-D") == 0) o.defines.push_back(optionValue(args, i, "-D"));
        else if (a.compare(0, 2, "-U") == 0) o.undefs.push_back(optionValue(args, i, "-U"));
        else if (a.compare(0, 2, "-o") == 0) o.output = optionValue(args, i, "-o");
        else if (a.size() > 1 && a[0] == '-') fatalError("未知选项 '" + a + "'");
        else {
            if (!o.input.empty()) fatalError("只能指定一个源文件");
            o.input = a;
            // 与 tcc 相同：-run 模式下，源文件之后的所有参数都属于被运行的程序
            if (o.mode == DriverMode::Run) {
                o.programArgs.assign(args.begin() + static_cast<std::ptrdiff_t>(i) + 1, args.end());
                break;
            }
        }
    }
    if (o.mode == DriverMode::None) fatalError("请指定 -run（编译并运行）或 -E（预处理）");
    if (o.input.empty()) fatalError("没有指定源文件");
    if (!o.output.empty() && o.mode != DriverMode::Preprocess) fatalError("-o 只能与 -E 一起使用（不支持生成可执行文件）");
    return o;
}

std::string formatDiagnostic(const CompileError& e, const std::string& lineText) {
    std::string s = e.what();
    s += '\n';
    if (lineText.empty() || e.loc().line <= 0) return s;
    std::string num = std::to_string(e.loc().line);
    s += "    " + num + " | " + lineText + "\n";
    s += "    " + std::string(num.size(), ' ') + " | ";
    // 光标前的部分：制表符原样保留，其它字符换成空格，这样 ^ 才能和原文对齐
    int col = e.loc().col;
    for (int i = 0; i + 1 < col && i < static_cast<int>(lineText.size()); ++i)
        s += lineText[static_cast<size_t>(i)] == '\t' ? '\t' : ' ';
    s += "^\n";
    return s;
}

// 根据错误位置中的文件名重新读取出错的那一行（读不到则返回空串）
static std::string errorLine(const CompileError& e) {
    const SourceLoc& loc = e.loc();
    if (!loc.file || loc.line <= 0 || !fileExists(*loc.file)) return "";
    try {
        return loadSourceFile(*loc.file)->lineText(loc.line);
    } catch (const CompileError&) {
        return "";
    }
}

int runDriver(const std::vector<std::string>& args, std::ostream& out, std::ostream& err) {
    if (args.empty()) {
        out << usageText();
        return 0;
    }
    try {
        DriverOptions o = parseArgs(args);
        if (o.mode == DriverMode::Help) {
            out << usageText();
            return 0;
        }
        if (o.mode == DriverMode::Version) {
            out << versionString() << '\n';
            return 0;
        }

        Compiler c;
        c.setConstFolding(o.foldConstants);
        for (const std::string& d : o.includePaths) c.addIncludePath(d);
        for (const std::string& d : o.defines) c.define(d);
        for (const std::string& u : o.undefs) c.undef(u);

        if (o.mode == DriverMode::Preprocess) {
            std::string text = c.preprocessFile(o.input);
            if (o.output.empty()) {
                out << text;
            } else {
                std::ofstream f(o.output, std::ios::binary);
                if (!f) fatalError("无法写入文件 '" + o.output + "'");
                f << text;
            }
            return 0;
        }

        c.compileFile(o.input);
        c.relocate();
        // 构造 argv：argv[0] 是源文件名，与 tcc -run 一致；按 C 标准以 nullptr 结尾
        std::vector<std::string> argStore;
        argStore.push_back(o.input);
        argStore.insert(argStore.end(), o.programArgs.begin(), o.programArgs.end());
        std::vector<char*> argv;
        for (std::string& s : argStore) argv.push_back(&s[0]);
        argv.push_back(nullptr);
        out.flush();
        return c.run(static_cast<int>(argStore.size()), argv.data());
    } catch (const CompileError& e) {
        err << formatDiagnostic(e, errorLine(e));
        return 1;
    }
}

} // namespace mtcc

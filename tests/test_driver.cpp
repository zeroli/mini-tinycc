#include "test_framework.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "compiler.h"
#include "driver.h"

namespace fs = std::filesystem;
using namespace mtcc;

static bool contains(const std::string& s, const std::string& sub) { return s.find(sub) != std::string::npos; }

TEST(Driver, ParseArgs) {
    DriverOptions o = parseArgs({"-I", "inc", "-Iinc2", "-DA=1", "-D", "B", "-UC", "-O0", "-run", "a.c", "x", "-y"});
    EXPECT_TRUE(o.mode == DriverMode::Run);
    EXPECT_EQ(o.includePaths.size(), 2u);
    EXPECT_EQ(o.includePaths[1], std::string("inc2"));
    EXPECT_EQ(o.defines[0], std::string("A=1"));
    EXPECT_EQ(o.defines[1], std::string("B"));
    EXPECT_EQ(o.undefs[0], std::string("C"));
    EXPECT_FALSE(o.foldConstants);
    EXPECT_EQ(o.input, std::string("a.c"));
    // 源文件之后的参数（包括看起来像选项的 -y）都交给被运行的程序
    EXPECT_EQ(o.programArgs.size(), 2u);
    EXPECT_EQ(o.programArgs[1], std::string("-y"));

    o = parseArgs({"-E", "a.c", "-o", "a.i"});
    EXPECT_TRUE(o.mode == DriverMode::Preprocess);
    EXPECT_EQ(o.output, std::string("a.i"));
    EXPECT_TRUE(parseArgs({"-run", "-h"}).mode == DriverMode::Help);
    EXPECT_TRUE(parseArgs({"-v"}).mode == DriverMode::Version);
}

TEST(Driver, ParseArgsErrors) {
    auto err = [](const std::vector<std::string>& a) {
        try {
            parseArgs(a);
        } catch (const CompileError& e) {
            return e.message();
        }
        return std::string();
    };
    EXPECT_TRUE(contains(err({"a.c"}), "-run"));
    EXPECT_TRUE(contains(err({"-run"}), "没有指定源文件"));
    EXPECT_TRUE(contains(err({"-E", "-run", "a.c"}), "不能同时使用"));
    EXPECT_TRUE(contains(err({"-E", "a.c", "b.c"}), "只能指定一个源文件"));
    EXPECT_TRUE(contains(err({"-run", "-I"}), "-I 后面需要一个参数"));
    EXPECT_TRUE(contains(err({"-x", "a.c"}), "未知选项 '-x'"));
    EXPECT_TRUE(contains(err({"-o", "a.exe", "-run", "a.c"}), "-o 只能与 -E 一起使用"));
}

TEST(Driver, FormatDiagnostic) {
    SourceLoc loc{std::make_shared<const std::string>("a.c"), 12, 9};
    CompileError e(loc, "缺少 ';'");
    EXPECT_EQ(formatDiagnostic(e, "  int x = 1"),
              std::string("a.c:12:9: 错误: 缺少 ';'\n"
                          "    12 |   int x = 1\n"
                          "       |         ^\n"));
    // 制表符原样保留，保证 ^ 与原文对齐
    SourceLoc loc2{loc.file, 3, 3};
    EXPECT_EQ(formatDiagnostic(CompileError(loc2, "m"), "\tx;"),
              std::string("a.c:3:3: 错误: m\n    3 | \tx;\n      | \t ^\n"));
    // 没有源码行（例如链接错误）时只输出一行
    EXPECT_EQ(formatDiagnostic(CompileError(SourceLoc{}, "未定义的符号 'f'"), ""),
              std::string("错误: 未定义的符号 'f'\n"));
}

TEST(Driver, RunAndPreprocess) {
    fs::path dir = fs::temp_directory_path() / "minitcc_driver_test";
    fs::create_directories(dir);
    auto write = [](const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; };
    std::string prog = (dir / "prog.c").string();
    // main 的返回值成为进程退出码；argv[0] 是源文件名，其后是程序参数，argv[argc] 为 NULL
    write(prog, "int main(int argc, char **argv) {\n"
                "  if (argv[argc] != 0) return 99;\n"
                "  return argc * 10 + (argv[1][0] - '0') + K;\n}\n");
    std::ostringstream out, err;
    EXPECT_EQ(runDriver({"-DK=100", "-run", prog, "7", "x"}, out, err), 137);
    EXPECT_EQ(err.str(), std::string());

    // -E 输出到 ostream 与 -o 文件
    write(dir / "pp.c", "#define TWICE(x) ((x) * 2)\nint y = TWICE(N);\n");
    std::ostringstream out2, err2;
    EXPECT_EQ(runDriver({"-E", "-DN=21", (dir / "pp.c").string()}, out2, err2), 0);
    EXPECT_EQ(out2.str(), std::string("int y = ((21) * 2);\n"));
    std::string outFile = (dir / "pp.i").string();
    EXPECT_EQ(runDriver({"-E", "-DN=1", (dir / "pp.c").string(), "-o", outFile}, out2, err2), 0);
    std::ifstream in(outFile);
    std::string line;
    std::getline(in, line);
    EXPECT_EQ(line, std::string("int y = ((1) * 2);"));

    // 编译错误：退出码 1，诊断带源码行与 ^
    write(dir / "bad.c", "int main() {\n  return 1 +;\n}\n");
    std::ostringstream out3, err3;
    EXPECT_EQ(runDriver({"-run", (dir / "bad.c").string()}, out3, err3), 1);
    EXPECT_TRUE(contains(err3.str(), "bad.c:2:13: 错误:"));
    EXPECT_TRUE(contains(err3.str(), "    2 |   return 1 +;\n      |             ^\n"));

    // 参数错误与帮助
    std::ostringstream out4, err4;
    EXPECT_EQ(runDriver({"-bogus"}, out4, err4), 1);
    EXPECT_TRUE(contains(err4.str(), "未知选项"));
    EXPECT_EQ(runDriver({}, out4, err4), 0);
    EXPECT_TRUE(contains(out4.str(), "用法"));
}

// examples/ 下的每个示例程序都必须能被编译并链接
TEST(Driver, ExamplesCompile) {
    int n = 0;
    for (const auto& ent : fs::directory_iterator(fs::path(MINITCC_SOURCE_DIR) / "examples")) {
        if (ent.path().extension() != ".c") continue;
        ++n;
        std::string what;
        try {
            Compiler c;
            c.compileFile(ent.path().string());
            c.relocate();
            EXPECT_TRUE(c.getSymbol("main") != nullptr);
        } catch (const CompileError& e) {
            what = e.what();
        }
        EXPECT_EQ(what, std::string());
    }
    EXPECT_TRUE(n >= 7);
}

// preprocessor.h —— 预处理器
//
// 对应 tcc 的 tccpp.c：tcc 的 next() = next_nomacro()（词法）+ 宏展开 + 预处理指令。
// 我们的 Preprocessor 同样实现 TokenSource 接口，夹在 Lexer 与 Parser 之间：
//
//     Lexer(文件栈) ──原始 token──▶ Preprocessor ──展开后的 token──▶ Parser
//
// 支持：
//   #include "..." / <...>（含 #pragma once）、#define（对象宏/函数宏，# 字符串化，## 拼接，
//   __VA_ARGS__）、#undef、#if/#ifdef/#ifndef/#elif/#else/#endif（含 defined）、#error，
//   以及 __FILE__、__LINE__。
#pragma once

#include <deque>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "lexer.h"

namespace mtcc {

struct Macro {
    std::string name;
    bool funcLike = false;           // 函数宏：#define F(a, b) ...
    std::vector<std::string> params; // 形参名；变参宏的最后一个是 __VA_ARGS__
    bool variadic = false;
    std::vector<Token> body;         // 替换列表
};

class Preprocessor : public TokenSource {
public:
    explicit Preprocessor(std::shared_ptr<SourceFile> file);

    // 头文件搜索路径（-I）。<...> 只在这些目录中查找；"..." 先在当前文件所在目录查找
    void addIncludePath(const std::string& dir) { includePaths_.push_back(dir); }
    // 命令行形式的宏定义（-D）："NAME"（值为 1）、"NAME=VALUE"、"F(x)=VALUE"
    void defineFromSpec(const std::string& spec);
    void undef(const std::string& name) { macros_.erase(name); }
    bool isDefined(const std::string& name) const { return macros_.count(name) != 0; }

    Token next() override;

    // 预处理整个输入并输出为文本（minitcc -E）
    std::string preprocessToString();

private:
    struct CondState {
        bool taken = false;   // 这一组 #if/#elif/#else 中是否已经有分支被选中
        bool sawElse = false;
        SourceLoc loc;        // #if 所在位置（报“缺少 #endif”用）
    };
    // 每个正在读取的文件一帧（tcc 的 BufferedFile 栈 + ifdef_stack）
    struct Frame {
        std::unique_ptr<Lexer> lexer;
        std::vector<Token> unread; // 被“退回”的原始 token
        std::vector<CondState> conds;
    };

    // ---- 读 token ----
    Token rawNext();                // 当前文件的下一个原始 token
    Token readToken();              // 先取宏展开的结果，再取原始 token
    void unread(const Token& t);    // 退回最近一次 readToken 读到的 token
    std::vector<Token> readLine();  // 读到行尾（预处理指令用）

    // ---- 预处理指令 ----
    void directive(const Token& hash);
    void doDefine(const std::vector<Token>& line, const SourceLoc& loc);
    void doInclude(std::vector<Token> line, const SourceLoc& loc);
    void pushCond(bool cond, const SourceLoc& loc);
    void skipGroup();
    bool evalCondition(const std::vector<Token>& line, const SourceLoc& loc);
    std::string findInclude(const std::string& name, bool angled) const;

    // ---- 宏展开 ----
    bool expandMacro(const Token& t);
    std::vector<std::vector<Token>> collectArgs(const Macro& m, const Token& nameTok);
    std::vector<Token> substitute(const Macro& m, const std::vector<std::vector<Token>>& args);
    std::vector<Token> expandList(const std::vector<Token>& toks);
    Token stringize(const std::vector<Token>& arg, const SourceLoc& loc);
    Token paste(const Token& l, const Token& r);

    std::vector<Frame> frames_;
    std::deque<Token> pending_; // 宏展开产生、尚未交给调用者的 token
    bool lastRaw_ = false;      // 最近一次 readToken 的结果是否来自原始文件
    bool noRaw_ = false;        // 展开宏实参时为真：只处理 pending_，不读文件
    std::unordered_map<std::string, Macro> macros_;
    std::vector<std::string> includePaths_;
    std::set<std::string> onceFiles_; // 带有 #pragma once 的文件
};

} // namespace mtcc

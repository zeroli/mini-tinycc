// token.h —— 词法单元（Token）
//
// tcc 中 token 只是一个 int：小于 256 的是单字符标点，之后是关键字、
// 再之后是标识符在哈希表中的编号（tok_ident）。我们用一个枚举 + 结构体
// 来表达同样的信息，可读性更好。
#pragma once

#include <cstdint>
#include <memory>
#include <set>
#include <string>

#include "diag.h"

namespace mtcc {

enum class TK : int {
    Eof,
    Ident,  // 标识符
    Number, // 整数常量（字符常量也归为此类，C 中 'a' 的类型就是 int）
    String, // 字符串字面量

    // ---- 关键字 ----
    KwVoid, KwChar, KwShort, KwInt, KwLong, KwSigned, KwUnsigned,
    KwStruct, KwUnion, KwEnum, KwTypedef, KwStatic, KwExtern, KwConst, KwVolatile,
    KwSizeof, KwIf, KwElse, KwWhile, KwDo, KwFor, KwReturn, KwBreak, KwContinue,
    KwSwitch, KwCase, KwDefault, KwGoto,

    // ---- 标点符号 ----
    LParen, RParen, LBrace, RBrace, LBracket, RBracket,
    Semi, Comma, Dot, Arrow, Ellipsis,
    Inc, Dec,                       // ++ --
    Amp, Star, Plus, Minus, Tilde, Not,
    Slash, Percent, Shl, Shr,
    Lt, Gt, Le, Ge, Eq, Ne,
    Xor, Or, AndAnd, OrOr, Question, Colon,
    Assign, MulAssign, DivAssign, ModAssign, AddAssign, SubAssign,
    ShlAssign, ShrAssign, AndAssign, XorAssign, OrAssign,
    Hash, HashHash,                 // # ##（仅预处理器使用）
};

struct Token {
    TK kind = TK::Eof;
    std::string text;      // 原始拼写，例如 "0x1F"、"while"、"+="
    uint64_t ival = 0;     // Number: 数值
    bool isUnsigned = false; // Number: 带 u 后缀
    bool isLong = false;     // Number: 带 l/ll 后缀
    bool isChar = false;     // Number: 来自字符常量 'x'
    std::string sval;      // String: 转义处理后的内容（不含结尾 '\0'）
    SourceLoc loc;
    bool bol = false;          // 是否位于一行的开头（预处理指令需要）
    bool spaceBefore = false;  // 前面是否有空白（宏的 # 字符串化需要）
    // 隐藏集（hide set）：产生这个 token 的宏展开链上的所有宏名。
    // 处在某宏隐藏集里的 token 不会再被该宏展开 —— 这就是 #define X X+1 不会无限递归的原因。
    std::shared_ptr<const std::set<std::string>> hideset;

    bool is(TK k) const { return kind == k; }
    // 关键字也算“类标识符”，预处理器做宏替换时需要按名字匹配
    bool isIdentLike() const;
};

// 返回 token 种类的可读名字，用于错误信息，例如 "'+='"、"标识符"
std::string tokenKindName(TK k);

} // namespace mtcc

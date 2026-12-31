#include "lexer.h"

#include <cctype>
#include <unordered_map>

namespace mtcc {

// ---------------------------------------------------------------------------
// token 名字表
// ---------------------------------------------------------------------------

namespace {

struct KeywordEntry {
    const char* text;
    TK kind;
};

// 关键字与标点的拼写。tcc 在 tcctok.h 中用宏列出全部关键字，思路相同。
const KeywordEntry kKeywords[] = {
    {"void", TK::KwVoid},       {"char", TK::KwChar},         {"short", TK::KwShort},
    {"int", TK::KwInt},         {"long", TK::KwLong},         {"signed", TK::KwSigned},
    {"unsigned", TK::KwUnsigned}, {"struct", TK::KwStruct},   {"union", TK::KwUnion},
    {"enum", TK::KwEnum},       {"typedef", TK::KwTypedef},   {"static", TK::KwStatic},
    {"extern", TK::KwExtern},   {"const", TK::KwConst},       {"volatile", TK::KwVolatile},
    {"sizeof", TK::KwSizeof},   {"if", TK::KwIf},             {"else", TK::KwElse},
    {"while", TK::KwWhile},     {"do", TK::KwDo},             {"for", TK::KwFor},
    {"return", TK::KwReturn},   {"break", TK::KwBreak},       {"continue", TK::KwContinue},
    {"switch", TK::KwSwitch},   {"case", TK::KwCase},         {"default", TK::KwDefault},
    {"goto", TK::KwGoto},
};

// 标点按长度从长到短排列，保证“最长匹配”（例如 ">>=" 优先于 ">>"）
const KeywordEntry kPuncts[] = {
    {"...", TK::Ellipsis}, {"<<=", TK::ShlAssign}, {">>=", TK::ShrAssign},
    {"->", TK::Arrow},     {"++", TK::Inc},        {"--", TK::Dec},
    {"<<", TK::Shl},       {">>", TK::Shr},        {"<=", TK::Le},
    {">=", TK::Ge},        {"==", TK::Eq},         {"!=", TK::Ne},
    {"&&", TK::AndAnd},    {"||", TK::OrOr},       {"*=", TK::MulAssign},
    {"/=", TK::DivAssign}, {"%=", TK::ModAssign},  {"+=", TK::AddAssign},
    {"-=", TK::SubAssign}, {"&=", TK::AndAssign},  {"^=", TK::XorAssign},
    {"|=", TK::OrAssign},  {"##", TK::HashHash},
    {"(", TK::LParen},     {")", TK::RParen},      {"{", TK::LBrace},
    {"}", TK::RBrace},     {"[", TK::LBracket},    {"]", TK::RBracket},
    {";", TK::Semi},       {",", TK::Comma},       {".", TK::Dot},
    {"&", TK::Amp},        {"*", TK::Star},        {"+", TK::Plus},
    {"-", TK::Minus},      {"~", TK::Tilde},       {"!", TK::Not},
    {"/", TK::Slash},      {"%", TK::Percent},     {"<", TK::Lt},
    {">", TK::Gt},         {"^", TK::Xor},         {"|", TK::Or},
    {"?", TK::Question},   {":", TK::Colon},       {"=", TK::Assign},
    {"#", TK::Hash},
};

const std::unordered_map<std::string, TK>& keywordMap() {
    static const std::unordered_map<std::string, TK> m = [] {
        std::unordered_map<std::string, TK> r;
        for (auto& e : kKeywords) r[e.text] = e.kind;
        return r;
    }();
    return m;
}

} // namespace

bool Token::isIdentLike() const {
    return kind == TK::Ident || (kind >= TK::KwVoid && kind <= TK::KwGoto);
}

std::string tokenKindName(TK k) {
    switch (k) {
    case TK::Eof: return "文件结尾";
    case TK::Ident: return "标识符";
    case TK::Number: return "数字";
    case TK::String: return "字符串";
    default: break;
    }
    for (auto& e : kKeywords)
        if (e.kind == k) return std::string("'") + e.text + "'";
    for (auto& e : kPuncts)
        if (e.kind == k) return std::string("'") + e.text + "'";
    return "?";
}

// ---------------------------------------------------------------------------
// Lexer
// ---------------------------------------------------------------------------

Lexer::Lexer(std::shared_ptr<SourceFile> file) : file_(std::move(file)), src_(file_->text) {}

char Lexer::peek(size_t ahead) const {
    size_t p = pos_ + ahead;
    return p < src_.size() ? src_[p] : '\0';
}

char Lexer::advance() {
    char c = peek();
    if (c == '\0') return c;
    ++pos_;
    if (c == '\n') {
        ++line_;
        col_ = 1;
    } else {
        ++col_;
    }
    return c;
}

SourceLoc Lexer::here() const { return SourceLoc{file_->name, line_, col_}; }

void Lexer::skipWhitespaceAndComments(bool& sawNewline, bool& sawSpace) {
    for (;;) {
        char c = peek();
        if (c == '\n') {
            sawNewline = true;
            sawSpace = true;
            advance();
        } else if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') {
            sawSpace = true;
            advance();
        } else if (c == '\\' && (peek(1) == '\n' || (peek(1) == '\r' && peek(2) == '\n'))) {
            // 续行符：反斜杠 + 换行 被当作不存在（不算新的一行）
            advance();
            if (peek() == '\r') advance();
            advance();
        } else if (c == '/' && peek(1) == '/') {
            while (peek() != '\n' && peek() != '\0') advance();
            sawSpace = true;
        } else if (c == '/' && peek(1) == '*') {
            SourceLoc start = here();
            advance();
            advance();
            while (!(peek() == '*' && peek(1) == '/')) {
                if (peek() == '\0') errorAt(start, "注释没有结束");
                advance();
            }
            advance();
            advance();
            sawSpace = true;
        } else {
            return;
        }
    }
}

Token Lexer::next() {
    bool sawNewline = false, sawSpace = false;
    skipWhitespaceAndComments(sawNewline, sawSpace);

    Token tok;
    tok.loc = here();
    tok.bol = atLineStart_ || sawNewline;
    tok.spaceBefore = sawSpace;
    atLineStart_ = false;

    char c = peek();
    if (c == '\0') {
        tok.kind = TK::Eof;
        tok.bol = true;
        return tok;
    }
    if (std::isdigit(static_cast<unsigned char>(c))) return lexNumber(std::move(tok));
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80)
        return lexIdent(std::move(tok));
    if (c == '\'') return lexChar(std::move(tok));
    if (c == '"') return lexString(std::move(tok));
    return lexPunct(std::move(tok));
}

Token Lexer::lexNumber(Token tok) {
    size_t start = pos_;
    uint64_t value = 0;
    int base = 10;
    if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
        base = 16;
        advance();
        advance();
        if (!std::isxdigit(static_cast<unsigned char>(peek())))
            errorAt(tok.loc, "十六进制数缺少数字");
    } else if (peek() == '0') {
        base = 8;
    }
    for (;;) {
        char c = peek();
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        if (d >= base) {
            if (base == 10 && (c == 'e' || c == 'E')) break; // 交给下面的浮点检查
            errorAt(tok.loc, "数字中有非法字符 '" + std::string(1, c) + "'");
        }
        value = value * base + d;
        advance();
    }
    if (peek() == '.' || peek() == 'e' || peek() == 'E')
        errorAt(tok.loc, "mini-tinycc 不支持浮点数");
    // 整数后缀：u、l、ll 的任意组合
    for (;;) {
        char c = peek();
        if (c == 'u' || c == 'U') {
            tok.isUnsigned = true;
            advance();
        } else if (c == 'l' || c == 'L') {
            tok.isLong = true;
            advance();
        } else {
            break;
        }
    }
    if (std::isalnum(static_cast<unsigned char>(peek())) || peek() == '_')
        errorAt(tok.loc, "非法的数字后缀");
    tok.kind = TK::Number;
    tok.ival = value;
    tok.text = src_.substr(start, pos_ - start);
    return tok;
}

Token Lexer::lexIdent(Token tok) {
    size_t start = pos_;
    // 与 GCC 10+ 一样，允许标识符中出现 UTF-8 字符（如中文变量名），
    // 这样 #error 中文信息、被 #if 0 跳过的中文文本也能正常切分
    auto identChar = [](char ch) {
        return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || static_cast<unsigned char>(ch) >= 0x80;
    };
    while (identChar(peek())) advance();
    tok.text = src_.substr(start, pos_ - start);
    auto& kw = keywordMap();
    auto it = kw.find(tok.text);
    tok.kind = it != kw.end() ? it->second : TK::Ident;
    return tok;
}

// 解析一个转义序列（反斜杠已被读掉之前调用：当前字符是 '\\'）
int Lexer::lexEscape() {
    SourceLoc loc = here();
    advance(); // 跳过 '\\'
    char c = advance();
    switch (c) {
    case 'n': return '\n';
    case 't': return '\t';
    case 'r': return '\r';
    case 'a': return '\a';
    case 'b': return '\b';
    case 'f': return '\f';
    case 'v': return '\v';
    case 'e': return 27; // GNU 扩展：ESC
    case '\\': return '\\';
    case '\'': return '\'';
    case '"': return '"';
    case '?': return '?';
    case 'x': {
        if (!std::isxdigit(static_cast<unsigned char>(peek()))) errorAt(loc, "\\x 后缺少十六进制数字");
        int v = 0;
        while (std::isxdigit(static_cast<unsigned char>(peek()))) {
            char h = advance();
            v = v * 16 + (std::isdigit(static_cast<unsigned char>(h)) ? h - '0' : (std::tolower(h) - 'a' + 10));
        }
        return v & 0xFF;
    }
    default:
        if (c >= '0' && c <= '7') {
            // 八进制转义，最多 3 位
            int v = c - '0';
            for (int i = 0; i < 2 && peek() >= '0' && peek() <= '7'; ++i) v = v * 8 + (advance() - '0');
            return v & 0xFF;
        }
        errorAt(loc, std::string("未知的转义序列 '\\") + c + "'");
    }
}

Token Lexer::lexChar(Token tok) {
    size_t start = pos_;
    advance(); // '
    int v;
    if (peek() == '\\') v = lexEscape();
    else if (peek() == '\'' || peek() == '\n' || peek() == '\0') errorAt(tok.loc, "空的字符常量");
    else v = static_cast<unsigned char>(advance());
    if (peek() != '\'') errorAt(tok.loc, "字符常量没有结束");
    advance();
    tok.kind = TK::Number;
    tok.isChar = true;
    tok.ival = static_cast<uint64_t>(static_cast<int64_t>(static_cast<signed char>(v))); // char 默认有符号
    tok.text = src_.substr(start, pos_ - start);
    return tok;
}

Token Lexer::lexString(Token tok) {
    size_t start = pos_;
    advance(); // "
    std::string s;
    while (peek() != '"') {
        if (peek() == '\n' || peek() == '\0') errorAt(tok.loc, "字符串没有结束");
        if (peek() == '\\') s.push_back(static_cast<char>(lexEscape()));
        else s.push_back(advance());
    }
    advance();
    tok.kind = TK::String;
    tok.sval = std::move(s);
    tok.text = src_.substr(start, pos_ - start);
    return tok;
}

Token Lexer::lexPunct(Token tok) {
    for (auto& e : kPuncts) {
        size_t n = std::char_traits<char>::length(e.text);
        if (src_.compare(pos_, n, e.text) == 0) {
            for (size_t i = 0; i < n; ++i) advance();
            tok.kind = e.kind;
            tok.text = e.text;
            return tok;
        }
    }
    errorAt(tok.loc, std::string("非法字符 '") + peek() + "'");
}

std::vector<Token> tokenize(std::shared_ptr<SourceFile> file) {
    Lexer lex(std::move(file));
    std::vector<Token> out;
    for (;;) {
        out.push_back(lex.next());
        if (out.back().kind == TK::Eof) break;
    }
    return out;
}

} // namespace mtcc

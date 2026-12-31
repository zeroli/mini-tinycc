#include "preprocessor.h"

#include <filesystem>
#include <functional>

namespace mtcc {

namespace fs = std::filesystem;

namespace {

// 把一段文本切成 token（不含 Eof）。用于 -D、# 字符串化与 ## 拼接的结果
std::vector<Token> lexText(const std::string& text, const std::string& name) {
    std::vector<Token> toks = tokenize(makeSourceFromString(text, name));
    toks.pop_back();
    return toks;
}

Token makeNumber(int64_t v, const SourceLoc& loc) {
    Token t;
    t.kind = TK::Number;
    t.ival = static_cast<uint64_t>(v);
    t.text = std::to_string(v);
    t.loc = loc;
    return t;
}

std::shared_ptr<const std::set<std::string>> addHide(const std::shared_ptr<const std::set<std::string>>& hs,
                                                     const std::string& name) {
    auto s = hs ? std::make_shared<std::set<std::string>>(*hs) : std::make_shared<std::set<std::string>>();
    s->insert(name);
    return s;
}

std::shared_ptr<const std::set<std::string>> unionHide(const std::shared_ptr<const std::set<std::string>>& a,
                                                       const std::shared_ptr<const std::set<std::string>>& b) {
    if (!a) return b;
    if (!b) return a;
    auto s = std::make_shared<std::set<std::string>>(*a);
    s->insert(b->begin(), b->end());
    return s;
}

} // namespace

Preprocessor::Preprocessor(std::shared_ptr<SourceFile> file) {
    Frame f;
    f.lexer = std::make_unique<Lexer>(std::move(file));
    frames_.push_back(std::move(f));
    // 预定义宏（tcc 在 tccdefs.h / tcc_predefs 中定义了一大批）
    defineFromSpec("__MINITCC__=1");
    defineFromSpec("__STDC__=1");
    defineFromSpec("__x86_64__=1");
#ifdef _WIN32
    defineFromSpec("_WIN32=1");
    defineFromSpec("_WIN64=1");
#else
    defineFromSpec("__linux__=1");
#endif
}

// ---------------------------------------------------------------------------
// 读 token
// ---------------------------------------------------------------------------

Token Preprocessor::rawNext() {
    Frame& f = frames_.back();
    if (!f.unread.empty()) {
        Token t = std::move(f.unread.back());
        f.unread.pop_back();
        return t;
    }
    return f.lexer->next();
}

Token Preprocessor::readToken() {
    if (!pending_.empty()) {
        Token t = std::move(pending_.front());
        pending_.pop_front();
        lastRaw_ = false;
        return t;
    }
    if (noRaw_) {
        lastRaw_ = false;
        return Token{};
    }
    lastRaw_ = true;
    return rawNext();
}

void Preprocessor::unread(const Token& t) {
    if (lastRaw_) frames_.back().unread.push_back(t);
    else pending_.push_front(t);
}

// 预处理指令以换行结束：一直读到下一个“位于行首”的 token 为止（它被退回）
std::vector<Token> Preprocessor::readLine() {
    std::vector<Token> out;
    for (;;) {
        Token t = rawNext();
        if (t.bol || t.is(TK::Eof)) {
            frames_.back().unread.push_back(std::move(t));
            return out;
        }
        out.push_back(std::move(t));
    }
}

// tcc 的 next()：取 token → 遇到行首的 # 就执行指令 → 遇到宏名就展开 → 否则交给语法分析器
Token Preprocessor::next() {
    for (;;) {
        Token t = readToken();
        bool raw = lastRaw_;
        if (raw && t.bol && t.is(TK::Hash)) {
            directive(t);
            continue;
        }
        if (raw && t.is(TK::Eof)) {
            Frame& f = frames_.back();
            if (!f.conds.empty()) errorAt(f.conds.back().loc, "#if 没有匹配的 #endif");
            if (frames_.size() > 1) { // 头文件读完了，回到包含它的文件
                frames_.pop_back();
                continue;
            }
            return t;
        }
        if (t.isIdentLike() && expandMacro(t)) continue;
        return t;
    }
}

std::string Preprocessor::preprocessToString() {
    std::string out;
    for (bool first = true;; first = false) {
        Token t = next();
        if (t.is(TK::Eof)) break;
        if (t.bol && !first) out += '\n';
        else if (t.spaceBefore && !first) out += ' ';
        out += t.text;
    }
    out += '\n';
    return out;
}

// ---------------------------------------------------------------------------
// 预处理指令（tcc 的 preprocess()）
// ---------------------------------------------------------------------------

void Preprocessor::directive(const Token& hash) {
    std::vector<Token> line = readLine();
    if (line.empty()) return; // 空指令：单独一个 #
    const Token& d = line[0];
    std::string name = d.text;
    std::vector<Token> args(line.begin() + 1, line.end());
    std::vector<CondState>& conds = frames_.back().conds;

    if (name == "define") {
        doDefine(args, d.loc);
    } else if (name == "undef") {
        if (args.empty() || !args[0].isIdentLike()) errorAt(d.loc, "#undef 后面需要宏名");
        macros_.erase(args[0].text);
    } else if (name == "include") {
        doInclude(args, d.loc);
    } else if (name == "ifdef" || name == "ifndef") {
        if (args.empty() || !args[0].isIdentLike()) errorAt(d.loc, "#" + name + " 后面需要宏名");
        bool def = isDefined(args[0].text);
        pushCond(name == "ifdef" ? def : !def, d.loc);
    } else if (name == "if") {
        pushCond(evalCondition(args, d.loc), d.loc);
    } else if (name == "elif" || name == "else") {
        // 能执行到这里，说明前面的分支正处于“被选中”状态：后面的分支一律跳过
        if (conds.empty()) errorAt(d.loc, "#" + name + " 没有匹配的 #if");
        if (conds.back().sawElse) errorAt(d.loc, "#" + name + " 出现在 #else 之后");
        if (name == "else") conds.back().sawElse = true;
        skipGroup();
    } else if (name == "endif") {
        if (conds.empty()) errorAt(d.loc, "#endif 没有匹配的 #if");
        conds.pop_back();
    } else if (name == "error") {
        std::string msg;
        for (const Token& t : args) msg += (msg.empty() ? "" : " ") + t.text;
        errorAt(d.loc, "#error " + msg);
    } else if (name == "pragma") {
        if (!args.empty() && args[0].text == "once") onceFiles_.insert(*frames_.back().lexer->file()->name);
        // 其他 #pragma 一律忽略
    } else {
        errorAt(d.loc, "未知的预处理指令 '#" + name + "'");
    }
    (void)hash;
}

// #define 名字 替换列表
// #define 名字(参数, ...) 替换列表      —— 名字与 '(' 之间不能有空白，否则是对象宏
void Preprocessor::doDefine(const std::vector<Token>& line, const SourceLoc& loc) {
    if (line.empty() || !line[0].isIdentLike()) errorAt(loc, "#define 后面需要宏名");
    Macro m;
    m.name = line[0].text;
    if (m.name == "defined") errorAt(line[0].loc, "不能定义名为 'defined' 的宏");
    size_t i = 1;
    auto at = [&](size_t k) -> const Token& {
        if (k >= line.size()) errorAt(loc, "宏 '" + m.name + "' 的参数列表没有结束");
        return line[k];
    };
    if (i < line.size() && line[i].is(TK::LParen) && !line[i].spaceBefore) {
        m.funcLike = true;
        ++i;
        if (at(i).is(TK::RParen)) {
            ++i;
        } else {
            for (;;) {
                const Token& p = at(i++);
                if (p.is(TK::Ellipsis)) {
                    m.variadic = true;
                    m.params.push_back("__VA_ARGS__");
                    if (!at(i++).is(TK::RParen)) errorAt(p.loc, "'...' 必须是最后一个宏参数");
                    break;
                }
                if (!p.isIdentLike()) errorAt(p.loc, "宏参数必须是标识符");
                for (const std::string& q : m.params)
                    if (q == p.text) errorAt(p.loc, "宏参数 '" + p.text + "' 重复");
                m.params.push_back(p.text);
                const Token& sep = at(i++);
                if (sep.is(TK::RParen)) break;
                if (!sep.is(TK::Comma)) errorAt(sep.loc, "宏参数列表中需要 ',' 或 ')'");
            }
        }
    }
    m.body.assign(line.begin() + static_cast<std::ptrdiff_t>(i), line.end());
    if (!m.body.empty()) {
        m.body.front().spaceBefore = false;
        if (m.body.front().is(TK::HashHash) || m.body.back().is(TK::HashHash))
            errorAt(loc, "'##' 不能出现在宏替换列表的开头或结尾");
    }
    if (m.funcLike) {
        for (size_t k = 0; k < m.body.size(); ++k) {
            if (!m.body[k].is(TK::Hash)) continue;
            bool ok = k + 1 < m.body.size() && m.body[k + 1].isIdentLike();
            if (ok) {
                ok = false;
                for (const std::string& q : m.params) ok = ok || q == m.body[k + 1].text;
            }
            if (!ok) errorAt(m.body[k].loc, "'#' 后面必须是宏参数");
        }
    }
    // 重复定义时直接覆盖（tcc 在定义不同时给出警告）
    macros_[m.name] = std::move(m);
}

void Preprocessor::defineFromSpec(const std::string& spec) {
    size_t eq = spec.find('=');
    std::string text = eq == std::string::npos ? spec + " 1" : spec.substr(0, eq) + " " + spec.substr(eq + 1);
    std::vector<Token> toks = lexText(text, "<命令行>");
    if (!toks.empty()) doDefine(toks, toks[0].loc);
}

std::string Preprocessor::findInclude(const std::string& name, bool angled) const {
    std::error_code ec;
    if (fs::path(name).is_absolute()) return fs::exists(name, ec) ? name : "";
    if (!angled) {
        // "..." 先在当前文件所在的目录中查找
        fs::path cur(*frames_.back().lexer->file()->name);
        fs::path p = cur.parent_path() / name;
        if (fs::exists(p, ec) && !fs::is_directory(p, ec)) return p.string();
    }
    for (const std::string& dir : includePaths_) {
        fs::path p = fs::path(dir) / name;
        if (fs::exists(p, ec) && !fs::is_directory(p, ec)) return p.string();
    }
    return "";
}

// #include "file" 或 #include <file>：把文件压入文件栈，之后的 token 先从它里面读
void Preprocessor::doInclude(std::vector<Token> line, const SourceLoc& loc) {
    // 文件名不是直接写出来的（#include MACRO），先做宏展开
    if (!line.empty() && !line[0].is(TK::String) && !line[0].is(TK::Lt)) line = expandList(line);
    if (line.empty()) errorAt(loc, "#include 后面需要文件名");
    std::string name;
    bool angled = false;
    if (line[0].is(TK::String)) {
        if (line.size() != 1) errorAt(line[1].loc, "#include 的文件名后有多余的内容");
        name = line[0].sval;
    } else if (line[0].is(TK::Lt)) {
        // <stdio.h> 被词法分析器切成了 < stdio . h > 几个 token，把它们拼回去
        angled = true;
        size_t i = 1;
        for (; i < line.size() && !line[i].is(TK::Gt); ++i) name += (line[i].spaceBefore && i > 1 ? " " : "") + line[i].text;
        if (i >= line.size()) errorAt(loc, "#include <...> 缺少 '>'");
        if (i + 1 != line.size()) errorAt(line[i + 1].loc, "#include 的文件名后有多余的内容");
    } else {
        errorAt(loc, "#include 后面需要 \"文件名\" 或 <文件名>");
    }
    std::string path = findInclude(name, angled);
    if (path.empty()) errorAt(loc, "找不到头文件 '" + name + "'");
    if (onceFiles_.count(path)) return;
    if (frames_.size() >= 64) errorAt(loc, "#include 嵌套太深（是否出现了循环包含？）");
    Frame f;
    f.lexer = std::make_unique<Lexer>(loadSourceFile(path));
    frames_.push_back(std::move(f));
}

void Preprocessor::pushCond(bool cond, const SourceLoc& loc) {
    CondState c;
    c.taken = cond;
    c.loc = loc;
    frames_.back().conds.push_back(c);
    if (!cond) skipGroup();
}

// 跳过一个未被选中的条件组，直到遇到同一层的 #elif（条件为真）/#else（之前没有分支被选中）/#endif。
// 被跳过的代码只做词法分析，不做宏展开（tcc 的 preprocess_skip）。
void Preprocessor::skipGroup() {
    int depth = 0;
    for (;;) {
        Token t = rawNext();
        if (t.is(TK::Eof)) errorAt(frames_.back().conds.back().loc, "#if 没有匹配的 #endif");
        if (!(t.bol && t.is(TK::Hash))) continue;
        std::vector<Token> line = readLine();
        if (line.empty()) continue;
        const std::string& n = line[0].text;
        if (n == "if" || n == "ifdef" || n == "ifndef") {
            ++depth;
            continue;
        }
        if (depth > 0) {
            if (n == "endif") --depth;
            continue;
        }
        CondState& c = frames_.back().conds.back();
        if (n == "endif") {
            frames_.back().conds.pop_back();
            return;
        }
        if (n == "else") {
            if (c.sawElse) errorAt(line[0].loc, "#else 出现在 #else 之后");
            c.sawElse = true;
            if (!c.taken) {
                c.taken = true;
                return;
            }
        } else if (n == "elif") {
            if (c.sawElse) errorAt(line[0].loc, "#elif 出现在 #else 之后");
            if (!c.taken && evalCondition(std::vector<Token>(line.begin() + 1, line.end()), line[0].loc)) {
                c.taken = true;
                return;
            }
        }
    }
}

// #if 的常量表达式：
//   1. 先把 defined X / defined(X) 换成 1 或 0（必须在宏展开之前，否则 X 会被展开掉）；
//   2. 宏展开；
//   3. 剩下的标识符一律当作 0；
//   4. 用一个小型递归下降求值器计算（tcc 则是直接复用了 C 语法分析器的 expr_const）。
bool Preprocessor::evalCondition(const std::vector<Token>& line, const SourceLoc& loc) {
    std::vector<Token> toks;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i].is(TK::Ident) && line[i].text == "defined") {
            bool paren = i + 1 < line.size() && line[i + 1].is(TK::LParen);
            size_t k = i + (paren ? 2 : 1);
            if (k >= line.size() || !line[k].isIdentLike()) errorAt(line[i].loc, "defined 后面需要宏名");
            if (paren && (k + 1 >= line.size() || !line[k + 1].is(TK::RParen))) errorAt(line[i].loc, "defined( 缺少 ')'");
            toks.push_back(makeNumber(isDefined(line[k].text) ? 1 : 0, line[i].loc));
            i = paren ? k + 1 : k;
        } else {
            toks.push_back(line[i]);
        }
    }
    toks = expandList(toks);
    for (Token& t : toks)
        if (t.isIdentLike()) t = makeNumber(0, t.loc);
    if (toks.empty()) errorAt(loc, "#if 缺少表达式");

    size_t pos = 0;
    auto cur = [&]() -> const Token& {
        static const Token eof;
        return pos < toks.size() ? toks[pos] : eof;
    };
    auto fail = [&]() {
        errorAt(pos < toks.size() ? toks[pos].loc : loc, "#if 表达式有误");
    };
    std::function<int64_t()> cond;
    // 二元运算按优先级分层：每层是 { 运算符... }
    static const std::vector<std::vector<TK>> levels = {
        {TK::OrOr}, {TK::AndAnd}, {TK::Or}, {TK::Xor}, {TK::Amp}, {TK::Eq, TK::Ne},
        {TK::Lt, TK::Gt, TK::Le, TK::Ge}, {TK::Shl, TK::Shr}, {TK::Plus, TK::Minus},
        {TK::Star, TK::Slash, TK::Percent},
    };
    std::function<int64_t(size_t)> binary;
    std::function<int64_t()> unary = [&]() -> int64_t {
        const Token& t = cur();
        switch (t.kind) {
        case TK::Plus: ++pos; return unary();
        case TK::Minus: ++pos; return -unary();
        case TK::Not: ++pos; return !unary();
        case TK::Tilde: ++pos; return ~unary();
        case TK::Number: ++pos; return static_cast<int64_t>(t.ival);
        case TK::LParen: {
            ++pos;
            int64_t v = cond();
            if (!cur().is(TK::RParen)) fail();
            ++pos;
            return v;
        }
        default: fail();
        }
        return 0;
    };
    binary = [&](size_t lv) -> int64_t {
        if (lv == levels.size()) return unary();
        int64_t a = binary(lv + 1);
        for (;;) {
            TK op = cur().kind;
            bool match = false;
            for (TK k : levels[lv]) match = match || k == op;
            if (!match) return a;
            SourceLoc oploc = cur().loc;
            ++pos;
            // && 与 || 的短路：右边的除零不报错
            int64_t b = binary(lv + 1);
            switch (op) {
            case TK::OrOr: a = a || b; break;
            case TK::AndAnd: a = a && b; break;
            case TK::Or: a |= b; break;
            case TK::Xor: a ^= b; break;
            case TK::Amp: a &= b; break;
            case TK::Eq: a = a == b; break;
            case TK::Ne: a = a != b; break;
            case TK::Lt: a = a < b; break;
            case TK::Gt: a = a > b; break;
            case TK::Le: a = a <= b; break;
            case TK::Ge: a = a >= b; break;
            case TK::Shl: a = static_cast<int64_t>(static_cast<uint64_t>(a) << (b & 63)); break;
            case TK::Shr: a >>= (b & 63); break;
            case TK::Plus: a += b; break;
            case TK::Minus: a -= b; break;
            case TK::Star: a *= b; break;
            case TK::Slash:
            case TK::Percent:
                if (b == 0) errorAt(oploc, "#if 表达式中除以零");
                a = op == TK::Slash ? a / b : a % b;
                break;
            default: break;
            }
        }
    };
    cond = [&]() -> int64_t {
        int64_t c = binary(0);
        if (!cur().is(TK::Question)) return c;
        ++pos;
        int64_t a = cond();
        if (!cur().is(TK::Colon)) fail();
        ++pos;
        int64_t b = cond();
        return c ? a : b;
    };
    int64_t v = cond();
    if (pos != toks.size()) fail();
    return v != 0;
}

// ---------------------------------------------------------------------------
// 宏展开（tcc 的 macro_subst_tok / macro_subst）
// ---------------------------------------------------------------------------

// 若 t 是一个可以展开的宏，把展开结果放到 pending_ 的最前面并返回 true。
// 展开结果会被重新扫描（下一次 next() 从 pending_ 读到它们），从而实现嵌套展开；
// 隐藏集保证同一个宏不会在自己的展开结果中再次展开。
bool Preprocessor::expandMacro(const Token& t) {
    if (t.hideset && t.hideset->count(t.text)) return false;
    auto it = macros_.find(t.text);
    if (it == macros_.end()) {
        if (t.text == "__LINE__") {
            Token n = makeNumber(t.loc.line, t.loc);
            n.bol = t.bol;
            n.spaceBefore = t.spaceBefore;
            pending_.push_front(n);
            return true;
        }
        if (t.text == "__FILE__") {
            std::string lit = "\"";
            for (char c : t.loc.file ? *t.loc.file : std::string()) {
                if (c == '\\' || c == '"') lit += '\\';
                lit += c;
            }
            lit += '"';
            Token s = lexText(lit, "<__FILE__>")[0];
            s.loc = t.loc;
            s.bol = t.bol;
            s.spaceBefore = t.spaceBefore;
            pending_.push_front(s);
            return true;
        }
        return false;
    }
    const Macro m = it->second; // 拷贝一份：展开过程中可能遇到 #undef 之类改动宏表的情况
    std::vector<Token> out;
    if (m.funcLike) {
        // 函数宏的名字后面不是 '('，就不是一次宏调用：F 本身原样保留
        Token p = readToken();
        if (!p.is(TK::LParen)) {
            unread(p);
            return false;
        }
        out = substitute(m, collectArgs(m, t));
    } else {
        out = substitute(m, {});
    }
    auto hs = addHide(t.hideset, m.name);
    for (Token& o : out) {
        o.hideset = unionHide(o.hideset, hs);
        o.loc = t.loc; // 展开出来的 token 都报告在宏调用处
        o.bol = false;
    }
    if (!out.empty()) {
        out[0].bol = t.bol;
        out[0].spaceBefore = t.spaceBefore;
    }
    pending_.insert(pending_.begin(), out.begin(), out.end());
    return true;
}

// 收集函数宏的实参：按顶层逗号切分，括号内的逗号不算（F((a, b), c) 只有两个实参）
std::vector<std::vector<Token>> Preprocessor::collectArgs(const Macro& m, const Token& nameTok) {
    std::vector<std::vector<Token>> args(1);
    int depth = 0;
    for (;;) {
        Token a = readToken();
        if (a.is(TK::Eof)) errorAt(nameTok.loc, "宏 '" + m.name + "' 的调用没有结束，缺少 ')'");
        if (a.is(TK::LParen)) {
            ++depth;
        } else if (a.is(TK::RParen)) {
            if (depth == 0) break;
            --depth;
        } else if (a.is(TK::Comma) && depth == 0 && !(m.variadic && args.size() == m.params.size())) {
            // 变参宏的 __VA_ARGS__ 吃掉剩下的所有实参（包括其中的逗号）
            args.emplace_back();
            continue;
        }
        args.back().push_back(std::move(a));
    }
    if (m.params.empty() && args.size() == 1 && args[0].empty()) args.clear(); // F()
    if (m.variadic && args.size() + 1 == m.params.size()) args.emplace_back(); // 省略了全部变参
    if (args.size() != m.params.size())
        errorAt(nameTok.loc, "宏 '" + m.name + "' 需要 " + std::to_string(m.params.size()) + " 个参数，实际给了 " +
                                 std::to_string(args.size()) + " 个");
    return args;
}

// 用实参替换替换列表中的形参：
//   #x      → 实参的拼写变成字符串字面量（不展开）
//   x ## y  → 两侧 token 拼接成一个新 token（实参不展开）
//   其他 x  → 实参先完全展开，再代入
std::vector<Token> Preprocessor::substitute(const Macro& m, const std::vector<std::vector<Token>>& args) {
    auto paramIndex = [&](const Token& t) -> int {
        if (!t.isIdentLike()) return -1;
        for (size_t i = 0; i < m.params.size(); ++i)
            if (m.params[i] == t.text) return static_cast<int>(i);
        return -1;
    };
    const std::vector<Token>& body = m.body;
    std::vector<Token> out;
    for (size_t i = 0; i < body.size(); ++i) {
        const Token& b = body[i];
        if (m.funcLike && b.is(TK::Hash)) {
            Token s = stringize(args[static_cast<size_t>(paramIndex(body[i + 1]))], b.loc);
            s.spaceBefore = b.spaceBefore;
            out.push_back(s);
            ++i;
            continue;
        }
        if (b.is(TK::HashHash)) {
            const Token& rhs = body[i + 1];
            int pi = paramIndex(rhs);
            std::vector<Token> r = pi >= 0 ? args[static_cast<size_t>(pi)] : std::vector<Token>{rhs};
            ++i;
            if (r.empty()) continue;
            if (out.empty()) {
                out.insert(out.end(), r.begin(), r.end());
            } else {
                out.back() = paste(out.back(), r[0]);
                out.insert(out.end(), r.begin() + 1, r.end());
            }
            continue;
        }
        int pi = paramIndex(b);
        if (pi >= 0) {
            const std::vector<Token>& a = args[static_cast<size_t>(pi)];
            bool nextPaste = i + 1 < body.size() && body[i + 1].is(TK::HashHash);
            std::vector<Token> v = nextPaste ? a : expandList(a);
            if (!v.empty()) v[0].spaceBefore = b.spaceBefore;
            out.insert(out.end(), v.begin(), v.end());
            continue;
        }
        out.push_back(b);
    }
    return out;
}

// 对一个孤立的 token 列表做完整的宏展开（用于实参预展开与 #if 表达式）
std::vector<Token> Preprocessor::expandList(const std::vector<Token>& toks) {
    std::deque<Token> savedPending = std::move(pending_);
    bool savedNoRaw = noRaw_;
    pending_.assign(toks.begin(), toks.end());
    noRaw_ = true;
    std::vector<Token> out;
    for (;;) {
        Token t = next();
        if (t.is(TK::Eof)) break;
        out.push_back(std::move(t));
    }
    pending_ = std::move(savedPending);
    noRaw_ = savedNoRaw;
    return out;
}

// #x：把实参的拼写变成字符串字面量。token 之间有空白的地方放一个空格；
// 实参中的字符串/字符常量里的 " 与 \ 要转义
Token Preprocessor::stringize(const std::vector<Token>& arg, const SourceLoc& loc) {
    std::string s;
    for (size_t i = 0; i < arg.size(); ++i) {
        if (i > 0 && arg[i].spaceBefore) s += ' ';
        if (arg[i].is(TK::String) || (arg[i].is(TK::Number) && arg[i].isChar)) {
            for (char c : arg[i].text) {
                if (c == '"' || c == '\\') s += '\\';
                s += c;
            }
        } else {
            s += arg[i].text;
        }
    }
    std::string lit = "\"";
    for (char c : s) {
        if (c == '\n') continue;
        lit += c;
    }
    lit += '"';
    Token t = lexText(lit, "<#字符串化>")[0];
    t.loc = loc;
    return t;
}

// a ## b：把两个 token 的拼写连起来重新做词法分析，结果必须恰好是一个 token
Token Preprocessor::paste(const Token& l, const Token& r) {
    std::string text = l.text + r.text;
    std::vector<Token> toks;
    try {
        toks = lexText(text, "<##拼接>");
    } catch (const CompileError&) {
        toks.clear();
    }
    if (toks.size() != 1) errorAt(l.loc, "'##' 拼接 '" + l.text + "' 与 '" + r.text + "' 得不到一个有效的 token");
    Token t = toks[0];
    t.loc = l.loc;
    t.spaceBefore = l.spaceBefore;
    t.hideset = l.hideset;
    return t;
}

} // namespace mtcc

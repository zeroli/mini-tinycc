// lexer.h —— 词法分析器
//
// 对应 tcc 的 tccpp.c 中 next_nomacro() 一族函数：从字符流中切出一个个 token。
// 词法分析器是“按需”工作的：每调用一次 next() 返回下一个 token。
#pragma once

#include <memory>
#include <vector>

#include "source.h"
#include "token.h"

namespace mtcc {

// token 流接口。语法分析器只依赖这个接口，因此既可以直接读 Lexer，
// 也可以读经过宏展开的 Preprocessor（第 15 步）。
class TokenSource {
public:
    virtual ~TokenSource() = default;
    virtual Token next() = 0;
};

class Lexer : public TokenSource {
public:
    explicit Lexer(std::shared_ptr<SourceFile> file);

    Token next() override;

    const std::shared_ptr<SourceFile>& file() const { return file_; }

private:
    char peek(size_t ahead = 0) const;
    char advance();
    void skipWhitespaceAndComments(bool& sawNewline, bool& sawSpace);
    SourceLoc here() const;

    Token lexNumber(Token tok);
    Token lexIdent(Token tok);
    Token lexChar(Token tok);
    Token lexString(Token tok);
    Token lexPunct(Token tok);
    int lexEscape();

    std::shared_ptr<SourceFile> file_;
    const std::string& src_;
    size_t pos_ = 0;
    int line_ = 1;
    int col_ = 1;
    bool atLineStart_ = true;
};

// 便捷函数：把整个文件切成 token 列表（最后一个是 Eof）
std::vector<Token> tokenize(std::shared_ptr<SourceFile> file);

} // namespace mtcc

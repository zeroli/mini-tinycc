#include "diag.h"

namespace mtcc {

std::string SourceLoc::str() const {
    if (!file) return "";
    return *file + ":" + std::to_string(line) + ":" + std::to_string(col);
}

static std::string formatError(const SourceLoc& loc, const std::string& msg) {
    std::string where = loc.str();
    if (where.empty()) return "错误: " + msg;
    return where + ": 错误: " + msg;
}

CompileError::CompileError(const SourceLoc& loc, const std::string& msg)
    : std::runtime_error(formatError(loc, msg)), loc_(loc), msg_(msg) {}

void errorAt(const SourceLoc& loc, const std::string& msg) {
    throw CompileError(loc, msg);
}

void fatalError(const std::string& msg) { throw CompileError(SourceLoc{}, msg); }

} // namespace mtcc

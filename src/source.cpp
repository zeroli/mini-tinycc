#include "source.h"

#include <fstream>
#include <sstream>

#include "diag.h"

namespace mtcc {

std::string SourceFile::lineText(int line) const {
    if (line < 1) return "";
    size_t pos = 0;
    for (int i = 1; i < line; ++i) {
        pos = text.find('\n', pos);
        if (pos == std::string::npos) return "";
        ++pos;
    }
    size_t end = text.find('\n', pos);
    std::string s = text.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
    if (!s.empty() && s.back() == '\r') s.pop_back();
    return s;
}

std::shared_ptr<SourceFile> makeSourceFromString(const std::string& text,
                                                 const std::string& name) {
    auto f = std::make_shared<SourceFile>();
    f->name = std::make_shared<const std::string>(name);
    f->text = text;
    return f;
}

std::shared_ptr<SourceFile> loadSourceFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) fatalError("无法打开文件 '" + path + "'");
    std::ostringstream ss;
    ss << in.rdbuf();
    return makeSourceFromString(ss.str(), path);
}

bool fileExists(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return static_cast<bool>(in);
}

} // namespace mtcc

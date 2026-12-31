// host_symbols.h —— 在宿主进程中查找外部符号
//
// tcc -run 时，程序里调用的 printf、malloc 等函数并不由 tcc 编译，而是直接使用
// 宿主进程（tcc 自身）已经加载的 C 运行库：
//   Linux:   dlsym(RTLD_DEFAULT, "printf")     （tccrun.c / tccelf.c）
//   Windows: GetProcAddress(msvcrt.dll, ...)   （tccpe.c，tcc 在 Windows 上链接 msvcrt.dll）
// HostLibraries 封装了这两种平台差异。
#pragma once

#include <string>
#include <vector>

namespace mtcc {

class HostLibraries {
public:
    // 默认可见的库：Windows 上是 msvcrt.dll 与 kernel32.dll；类 Unix 系统上是进程中已加载的所有库
    HostLibraries();

    // 加载一个动态库，之后它导出的符号也可以被找到（tcc_add_library）。失败返回 false
    bool addLibrary(const std::string& name);
    // 按名字查找符号地址，找不到返回 nullptr
    void* lookup(const std::string& name) const;

private:
    std::vector<void*> handles_;
};

} // namespace mtcc

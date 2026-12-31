#include "host_symbols.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace mtcc {

HostLibraries::HostLibraries() {
#ifdef _WIN32
    addLibrary("msvcrt.dll");
    addLibrary("kernel32.dll");
#endif
}

bool HostLibraries::addLibrary(const std::string& name) {
#ifdef _WIN32
    HMODULE h = LoadLibraryA(name.c_str());
    if (!h) return false;
    handles_.push_back(reinterpret_cast<void*>(h));
#else
    void* h = dlopen(name.c_str(), RTLD_NOW | RTLD_GLOBAL);
    if (!h) return false;
    handles_.push_back(h);
#endif
    return true;
}

void* HostLibraries::lookup(const std::string& name) const {
#ifdef _WIN32
    for (void* h : handles_) {
        FARPROC p = GetProcAddress(reinterpret_cast<HMODULE>(h), name.c_str());
        if (p) return reinterpret_cast<void*>(p);
    }
    return nullptr;
#else
    // RTLD_DEFAULT：按进程的全局查找顺序搜索所有已加载的库（含用 RTLD_GLOBAL 加载的库）
    return dlsym(RTLD_DEFAULT, name.c_str());
#endif
}

} // namespace mtcc

#include "jit_memory.h"

#include <new>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace mtcc {

// 为了简单，代码与数据放在同一块“可读可写可执行”(RWX) 的内存里。
// tcc 会更讲究：分别对 text 段设置 RX、对 data 段设置 RW（见 tccrun.c 的 set_pages_executable）。
ExecMemory::ExecMemory(size_t size) : size_(size) {
    if (size_ == 0) size_ = 1;
#ifdef _WIN32
    ptr_ = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, size_, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
#else
    void* p = mmap(nullptr, size_, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ptr_ = p == MAP_FAILED ? nullptr : static_cast<uint8_t*>(p);
#endif
    if (!ptr_) throw std::bad_alloc();
}

ExecMemory::~ExecMemory() { release(); }

ExecMemory::ExecMemory(ExecMemory&& o) noexcept : ptr_(o.ptr_), size_(o.size_) {
    o.ptr_ = nullptr;
    o.size_ = 0;
}

ExecMemory& ExecMemory::operator=(ExecMemory&& o) noexcept {
    if (this != &o) {
        release();
        ptr_ = o.ptr_;
        size_ = o.size_;
        o.ptr_ = nullptr;
        o.size_ = 0;
    }
    return *this;
}

void ExecMemory::finalize() {
#ifdef _WIN32
    if (ptr_) FlushInstructionCache(GetCurrentProcess(), ptr_, size_);
#endif
}

void ExecMemory::release() {
    if (!ptr_) return;
#ifdef _WIN32
    VirtualFree(ptr_, 0, MEM_RELEASE);
#else
    munmap(ptr_, size_);
#endif
    ptr_ = nullptr;
}

} // namespace mtcc

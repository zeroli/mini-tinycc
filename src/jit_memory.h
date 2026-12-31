// jit_memory.h —— 可执行内存
//
// tcc -run 的核心（tccrun.c）：把重定位好的代码段拷贝到一块可执行内存中，
// 然后把其中 main 的地址转换为函数指针直接调用。
// Windows 上用 VirtualAlloc，类 Unix 系统上用 mmap。
#pragma once

#include <cstddef>
#include <cstdint>

namespace mtcc {

class ExecMemory {
public:
    ExecMemory() = default;
    explicit ExecMemory(size_t size);
    ~ExecMemory();

    ExecMemory(const ExecMemory&) = delete;
    ExecMemory& operator=(const ExecMemory&) = delete;
    ExecMemory(ExecMemory&& o) noexcept;
    ExecMemory& operator=(ExecMemory&& o) noexcept;

    uint8_t* ptr() const { return ptr_; }
    size_t size() const { return size_; }

    // 拷贝完代码之后调用：刷新指令缓存（x86 上其实不需要，但这是好习惯）
    void finalize();

private:
    void release();
    uint8_t* ptr_ = nullptr;
    size_t size_ = 0;
};

} // namespace mtcc

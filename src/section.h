// section.h —— 段（section）
//
// tcc 内部完全按照 ELF 的模型组织输出：text_section 存放机器码，
// data_section 存放已初始化数据，bss_section 存放零初始化数据……
// 每个 Section 就是一块可增长的字节缓冲区。代码生成器通过全局变量 ind
// （当前写入位置）直接往 text_section->data 里写字节。
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace mtcc {

class Section {
public:
    explicit Section(std::string name) : name_(std::move(name)) {}

    const std::string& name() const { return name_; }
    size_t size() const { return data_.size(); }
    const std::vector<uint8_t>& bytes() const { return data_; }
    uint8_t* data() { return data_.data(); }
    const uint8_t* data() const { return data_.data(); }

    void emit8(uint8_t v) { data_.push_back(v); }
    void emit16(uint16_t v) { emitBytes(&v, 2); }
    void emit32(uint32_t v) { emitBytes(&v, 4); }
    void emit64(uint64_t v) { emitBytes(&v, 8); }
    // 注意：x86-64 是小端序，这里直接按主机字节序拷贝即可
    void emitBytes(const void* p, size_t n) {
        auto b = static_cast<const uint8_t*>(p);
        data_.insert(data_.end(), b, b + n);
    }

    uint32_t read32(size_t pos) const {
        uint32_t v;
        std::memcpy(&v, &data_[pos], 4);
        return v;
    }
    void write32(size_t pos, uint32_t v) { std::memcpy(&data_[pos], &v, 4); }
    void write64(size_t pos, uint64_t v) { std::memcpy(&data_[pos], &v, 8); }
    void writeBytes(size_t pos, const void* p, size_t n) { std::memcpy(&data_[pos], p, n); }

    // 填充到 a 的倍数
    void alignTo(size_t a, uint8_t fill = 0) {
        while (data_.size() % a) data_.push_back(fill);
    }
    // 按对齐 a 分配 n 个零字节，返回其起始偏移
    size_t allocate(size_t n, size_t a) {
        alignTo(a);
        size_t off = data_.size();
        data_.resize(off + n, 0);
        return off;
    }
    // 截断或扩展到 n 字节（sizeof 求值时用来“撤销”生成的代码）
    void resize(size_t n) { data_.resize(n, 0); }

private:
    std::string name_;
    std::vector<uint8_t> data_;
};

} // namespace mtcc

// types.h —— C 类型系统
//
// tcc 用一个 CType { int t; Sym *ref; } 表示类型：t 的低位是基本类型
// （VT_INT、VT_PTR、VT_STRUCT…），再加上 VT_UNSIGNED、VT_ARRAY 等标志位；
// 指针/数组/函数/结构体的额外信息挂在 ref 指向的 Sym 上。
// 我们用一个更直观的树形结构 Type 表达同样的信息。
#pragma once

#include <memory>
#include <string>
#include <vector>

namespace mtcc {

enum class TypeKind { Void, Char, Short, Int, Long, Ptr, Array, Func, Struct, Union };

struct Type;
using TypePtr = std::shared_ptr<Type>;

struct Member {
    std::string name;
    TypePtr type;
    int offset = 0;
};

struct Param {
    std::string name;
    TypePtr type;
};

struct Type {
    TypeKind kind = TypeKind::Int;
    int size = 0;
    int align = 1;
    bool isUnsigned = false;

    TypePtr base;      // Ptr: 指向的类型；Array: 元素类型；Func: 返回类型
    int arrayLen = -1; // Array: 元素个数；-1 表示长度未知（如 int a[]）

    std::vector<Param> params; // Func: 参数列表
    bool variadic = false;     // Func: 是否有 ...
    bool hasProto = true;      // Func: 是否有原型（int f() 在 C 中表示“参数未知”）

    std::vector<Member> members; // Struct/Union: 成员
    bool complete = true;        // Struct/Union: 是否已定义成员（前向声明时为 false）
    std::string tag;             // Struct/Union/enum: 标签名
    bool isEnum = false;         // 枚举类型：表示上与 int 完全相同，只是名字不同

    bool isInteger() const {
        return kind == TypeKind::Char || kind == TypeKind::Short || kind == TypeKind::Int ||
               kind == TypeKind::Long;
    }
    bool isPtr() const { return kind == TypeKind::Ptr; }
    bool isArray() const { return kind == TypeKind::Array; }
    bool isFunc() const { return kind == TypeKind::Func; }
    bool isVoid() const { return kind == TypeKind::Void; }
    bool isStructOrUnion() const { return kind == TypeKind::Struct || kind == TypeKind::Union; }
    // 标量：可以放进一个寄存器、可以参与条件判断
    bool isScalar() const { return isInteger() || isPtr(); }

    const Member* findMember(const std::string& name) const;
};

// 基本类型（全局单例）
TypePtr tyVoid();
TypePtr tyChar();
TypePtr tyUChar();
TypePtr tyShort();
TypePtr tyUShort();
TypePtr tyInt();
TypePtr tyUInt();
TypePtr tyLong();
TypePtr tyULong();

// 派生类型
TypePtr pointerTo(TypePtr base);
TypePtr arrayOf(TypePtr elem, int len);
TypePtr funcType(TypePtr ret, std::vector<Param> params, bool variadic, bool hasProto = true);
// 新建一个尚未定义成员的 struct/union（不完整类型）
TypePtr newStructType(bool isUnion, const std::string& tag);
// 根据成员列表计算偏移、大小与对齐，使类型变为完整类型
void layoutStruct(Type& st, std::vector<Member> members);

// 把 n 向上对齐到 a 的倍数（a 必须是 2 的幂）
inline int alignTo(int n, int a) { return (n + a - 1) & ~(a - 1); }

// 类型是否相同（结构体按身份比较）
bool sameType(const TypePtr& a, const TypePtr& b);

// 整数提升：char/short 提升为 int
TypePtr integerPromote(const TypePtr& t);
// 寻常算术转换：二元运算两侧的公共类型
TypePtr usualArithConv(const TypePtr& a, const TypePtr& b);

// 用于错误信息与调试，例如 "int *"、"char [4]"
std::string typeToString(const TypePtr& t);

} // namespace mtcc

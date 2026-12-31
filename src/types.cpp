#include "types.h"

namespace mtcc {

const Member* Type::findMember(const std::string& name) const {
    for (auto& m : members)
        if (m.name == name) return &m;
    return nullptr;
}

static TypePtr makeBasic(TypeKind k, int size, bool isUnsigned) {
    auto t = std::make_shared<Type>();
    t->kind = k;
    t->size = size;
    t->align = size == 0 ? 1 : size;
    t->isUnsigned = isUnsigned;
    return t;
}

TypePtr tyVoid() { static TypePtr t = makeBasic(TypeKind::Void, 1, false); return t; }
TypePtr tyChar() { static TypePtr t = makeBasic(TypeKind::Char, 1, false); return t; }
TypePtr tyUChar() { static TypePtr t = makeBasic(TypeKind::Char, 1, true); return t; }
TypePtr tyShort() { static TypePtr t = makeBasic(TypeKind::Short, 2, false); return t; }
TypePtr tyUShort() { static TypePtr t = makeBasic(TypeKind::Short, 2, true); return t; }
TypePtr tyInt() { static TypePtr t = makeBasic(TypeKind::Int, 4, false); return t; }
TypePtr tyUInt() { static TypePtr t = makeBasic(TypeKind::Int, 4, true); return t; }
// 注意：Win64 上 C 的 long 是 32 位（LLP64），但为了简单与 LP64 一致，
// mini-tinycc 中 long 一律为 64 位。调用宿主函数时这只影响 long 型参数。
TypePtr tyLong() { static TypePtr t = makeBasic(TypeKind::Long, 8, false); return t; }
TypePtr tyULong() { static TypePtr t = makeBasic(TypeKind::Long, 8, true); return t; }

TypePtr pointerTo(TypePtr base) {
    auto t = makeBasic(TypeKind::Ptr, 8, true);
    t->base = std::move(base);
    return t;
}

TypePtr arrayOf(TypePtr elem, int len) {
    auto t = std::make_shared<Type>();
    t->kind = TypeKind::Array;
    t->size = len < 0 ? 0 : elem->size * len;
    t->align = elem->align;
    t->arrayLen = len;
    t->base = std::move(elem);
    return t;
}

TypePtr funcType(TypePtr ret, std::vector<Param> params, bool variadic, bool hasProto) {
    auto t = std::make_shared<Type>();
    t->kind = TypeKind::Func;
    t->size = 1;
    t->align = 1;
    t->base = std::move(ret);
    t->params = std::move(params);
    t->variadic = variadic;
    t->hasProto = hasProto;
    return t;
}

TypePtr newStructType(bool isUnion, const std::string& tag) {
    auto t = std::make_shared<Type>();
    t->kind = isUnion ? TypeKind::Union : TypeKind::Struct;
    t->size = 0;
    t->align = 1;
    t->complete = false;
    t->tag = tag;
    return t;
}

void layoutStruct(Type& st, std::vector<Member> members) {
    int offset = 0, size = 0, align = 1;
    for (auto& m : members) {
        int a = m.type->align;
        if (a > align) align = a;
        if (st.kind == TypeKind::Union) {
            m.offset = 0;
            if (m.type->size > size) size = m.type->size;
        } else {
            offset = alignTo(offset, a);
            m.offset = offset;
            offset += m.type->size;
            size = offset;
        }
    }
    st.members = std::move(members);
    st.align = align;
    st.size = alignTo(size, align);
    st.complete = true;
}

bool sameType(const TypePtr& a, const TypePtr& b) {
    if (a == b) return true;
    if (!a || !b || a->kind != b->kind) return false;
    switch (a->kind) {
    case TypeKind::Ptr: return sameType(a->base, b->base);
    case TypeKind::Array: return a->arrayLen == b->arrayLen && sameType(a->base, b->base);
    case TypeKind::Func:
        if (!sameType(a->base, b->base) || a->params.size() != b->params.size() ||
            a->variadic != b->variadic)
            return false;
        for (size_t i = 0; i < a->params.size(); ++i)
            if (!sameType(a->params[i].type, b->params[i].type)) return false;
        return true;
    case TypeKind::Struct:
    case TypeKind::Union: return false; // 不同的结构体对象就是不同类型
    default: return a->isUnsigned == b->isUnsigned;
    }
}

TypePtr integerPromote(const TypePtr& t) {
    if (t->kind == TypeKind::Char || t->kind == TypeKind::Short) return tyInt();
    return t;
}

TypePtr usualArithConv(const TypePtr& a0, const TypePtr& b0) {
    TypePtr a = integerPromote(a0), b = integerPromote(b0);
    // 提升之后只剩 int / long 两种宽度
    if (a->size != b->size) {
        TypePtr wide = a->size > b->size ? a : b;
        return wide; // 较宽的类型能表示较窄类型的全部值
    }
    if (a->isUnsigned || b->isUnsigned) return a->size == 8 ? tyULong() : tyUInt();
    return a->size == 8 ? tyLong() : tyInt();
}

std::string typeToString(const TypePtr& t) {
    if (!t) return "<null>";
    std::string u = t->isUnsigned ? "unsigned " : "";
    switch (t->kind) {
    case TypeKind::Void: return "void";
    case TypeKind::Char: return u + "char";
    case TypeKind::Short: return u + "short";
    case TypeKind::Int: return t->isEnum ? "enum " + (t->tag.empty() ? std::string("<匿名>") : t->tag) : u + "int";
    case TypeKind::Long: return u + "long";
    case TypeKind::Ptr: return typeToString(t->base) + " *";
    case TypeKind::Array:
        return typeToString(t->base) + " [" + (t->arrayLen < 0 ? "" : std::to_string(t->arrayLen)) + "]";
    case TypeKind::Func: {
        std::string s = typeToString(t->base) + " (";
        for (size_t i = 0; i < t->params.size(); ++i) {
            if (i) s += ", ";
            s += typeToString(t->params[i].type);
        }
        if (t->variadic) s += t->params.empty() ? "..." : ", ...";
        return s + ")";
    }
    case TypeKind::Struct: return "struct " + (t->tag.empty() ? std::string("<匿名>") : t->tag);
    case TypeKind::Union: return "union " + (t->tag.empty() ? std::string("<匿名>") : t->tag);
    }
    return "?";
}

} // namespace mtcc

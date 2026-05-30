#ifndef SKIPLIST_RESP_PROTOCOL_H
#define SKIPLIST_RESP_PROTOCOL_H

#include <string>
#include <vector>
#include <cstdint>
#include <optional>

namespace resp {

// RESP v2 数据类型
enum class Type {
    SimpleStr,    // +...\r\n
    Error,        // -...\r\n
    Integer,      // :...\r\n
    BulkStr,      // $len\r\n...\r\n
    Null,         // $-1\r\n
    Array,        // *len\r\n...
};

struct Value {
    Type type = Type::Null;
    std::string str;               // SimpleStr / Error / BulkStr
    int64_t integer = 0;           // Integer
    std::vector<Value> array;      // Array

    Value() : type(Type::Null) {}
    /*implicit*/ Value(Type t) : type(t) {}
    Value(Type t, std::string s) : type(t), str(std::move(s)) {}
    Value(Type t, int64_t n) : type(t), integer(n) {}
    Value(Type t, std::vector<Value> a) : type(t), array(std::move(a)) {}
};

// ——— 构造器 ———
Value ok();                               // +OK\r\n
Value err(const std::string& msg);        // -ERR msg\r\n
Value integer(int64_t n);                 // :n\r\n
Value bulk_string(const std::string& s);  // $len\r\ns\r\n
Value null_bulk();                        // $-1\r\n
Value array(const std::vector<Value>& items); // *len\r\n...
Value empty_array();                      // *0\r\n

// ——— 编码 ———
std::string encode(const Value& val);

// ——— 增量解析器 ———
// 处理 TCP 粘包/拆包：持续 feed 字节，返回已解析完成的命令列表。
class Parser {
public:
    Parser() = default;

    // 喂入数据，返回本次新解析完成的命令（可能为空）
    std::vector<Value> feed(const char* data, size_t len);
    std::vector<Value> feed(const std::string& data);

    // 缓冲区中是否还有未解析完的数据
    bool has_pending() const { return parse_offset_ < buffer_.size(); }

    // 重置解析器（连接断开时调用）
    void reset();

private:
    // 尝试从 buffer_ 的 parse_offset_ 位置解析一个完整 Value
    // 成功返回 Value 并推进 parse_offset_，失败返回 nullopt（数据不完整）
    std::optional<Value> parse_one();

    std::string buffer_;
    size_t parse_offset_ = 0;
};

} // namespace resp

#endif
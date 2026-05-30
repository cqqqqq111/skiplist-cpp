#include "resp_protocol.h"
#include <sstream>
#include <cstdlib>
#include <cstring>

namespace resp {

// ==================== 构造器 ====================

Value ok() {
    return {Type::SimpleStr, "OK"};
}

Value err(const std::string& msg) {
    return {Type::Error, "ERR " + msg};
}

Value integer(int64_t n) {
    return {Type::Integer, n};
}

Value bulk_string(const std::string& s) {
    return {Type::BulkStr, s};
}

Value null_bulk() {
    return {Type::Null};
}

Value array(const std::vector<Value>& items) {
    return {Type::Array, items};
}

Value empty_array() {
    return {Type::Array, std::vector<Value>{}};
}

// ==================== 编码 ====================

std::string encode(const Value& val) {
    switch (val.type) {
    case Type::SimpleStr:
        return "+" + val.str + "\r\n";
    case Type::Error:
        return "-" + val.str + "\r\n";
    case Type::Integer:
        return ":" + std::to_string(val.integer) + "\r\n";
    case Type::BulkStr:
        return "$" + std::to_string(val.str.size()) + "\r\n" + val.str + "\r\n";
    case Type::Null:
        return "$-1\r\n";
    case Type::Array: {
        std::string out = "*" + std::to_string(val.array.size()) + "\r\n";
        for (const auto& item : val.array) {
            out += encode(item);
        }
        return out;
    }
    }
    return "-ERR unknown type\r\n";
}

// ==================== Parser ====================

std::vector<Value> Parser::feed(const char* data, size_t len) {
    buffer_.append(data, len);
    std::vector<Value> results;
    while (true) {
        auto val = parse_one();
        if (!val) break;
        results.push_back(std::move(*val));
    }
    // 如果缓冲区已完全消费，清理它以节省内存
    if (parse_offset_ >= buffer_.size()) {
        buffer_.clear();
        parse_offset_ = 0;
    }
    return results;
}

std::vector<Value> Parser::feed(const std::string& data) {
    return feed(data.data(), data.size());
}

void Parser::reset() {
    buffer_.clear();
    parse_offset_ = 0;
}

// 读取直到 \r\n 的行（不含结尾的 \r\n），推进 parse_offset_
// 如果行不完整，返回 nullopt
static std::optional<std::string> read_line(const std::string& buf, size_t& offset) {
    size_t crlf = buf.find("\r\n", offset);
    if (crlf == std::string::npos) {
        return std::nullopt; // 数据不完整
    }
    std::string line = buf.substr(offset, crlf - offset);
    offset = crlf + 2;
    return line;
}

std::optional<Value> Parser::parse_one() {
    if (parse_offset_ >= buffer_.size()) {
        return std::nullopt;
    }

    char type_char = buffer_[parse_offset_];
    // 先读完类型前缀字节（+ - : $ *）
    // read_line 从 offset+1 开始找到 \r\n 结尾

    switch (type_char) {
    case '+': {
        parse_offset_++; // 跳过 '+'
        auto line = read_line(buffer_, parse_offset_);
        if (!line) { parse_offset_--; return std::nullopt; }
        return Value{Type::SimpleStr, *line};
    }
    case '-': {
        parse_offset_++;
        auto line = read_line(buffer_, parse_offset_);
        if (!line) { parse_offset_--; return std::nullopt; }
        return Value{Type::Error, *line};
    }
    case ':': {
        parse_offset_++;
        auto line = read_line(buffer_, parse_offset_);
        if (!line) { parse_offset_--; return std::nullopt; }
        return Value{Type::Integer, static_cast<int64_t>(std::strtoll(line->c_str(), nullptr, 10))};
    }
    case '$': {
        parse_offset_++;
        auto line = read_line(buffer_, parse_offset_);
        if (!line) { parse_offset_--; return std::nullopt; }

        int64_t len = std::strtoll(line->c_str(), nullptr, 10);
        if (len == -1) {
            return Value{Type::Null};
        }
        if (len < 0) {
            // 协议错误，跳过
            return Value{Type::Null};
        }

        size_t data_len = static_cast<size_t>(len);
        // 需要 data_len + 2（末尾 \r\n）
        if (parse_offset_ + data_len + 2 > buffer_.size()) {
            parse_offset_--; // 回退，数据不完整
            return std::nullopt;
        }

        std::string data = buffer_.substr(parse_offset_, data_len);
        parse_offset_ += data_len;

        // 跳过 \r\n
        if (parse_offset_ + 2 <= buffer_.size() &&
            buffer_[parse_offset_] == '\r' && buffer_[parse_offset_ + 1] == '\n') {
            parse_offset_ += 2;
        }

        return Value{Type::BulkStr, std::move(data)};
    }
    case '*': {
        parse_offset_++;
        auto line = read_line(buffer_, parse_offset_);
        if (!line) { parse_offset_--; return std::nullopt; }

        int64_t count = std::strtoll(line->c_str(), nullptr, 10);
        if (count == -1) {
            return Value{Type::Null}; // Null Array
        }
        if (count < 0) {
            return Value{Type::Array, std::vector<Value>{}};
        }

        std::vector<Value> items;
        items.reserve(static_cast<size_t>(count));

        for (int64_t i = 0; i < count; i++) {
            auto item = parse_one();
            if (!item) {
                // 回退已解析的 items + array 头
                // 简化：放弃本次解析，等更多数据
                items.clear();
                parse_offset_--; // 回退 '*'
                return std::nullopt;
            }
            items.push_back(std::move(*item));
        }

        return Value{Type::Array, std::move(items)};
    }
    default:
        // 非法字符，跳过
        parse_offset_++;
        return std::nullopt;
    }
}

} // namespace resp
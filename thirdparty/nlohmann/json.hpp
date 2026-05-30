#ifndef NLOHMANN_JSON_HPP
#define NLOHMANN_JSON_HPP

#include <map>
#include <vector>
#include <string>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <cstdlib>
#include <cstring>
#include <type_traits>

namespace nlohmann {

class json {
public:
    enum value_t {
        null,
        object,
        array,
        string,
        boolean,
        number_integer,
        number_float
    };

private:
    union value_union {
        bool boolean;
        long long integer;
        double floating;
        std::string* string;
        std::vector<json>* array;
        std::map<std::string, json>* object;
    };

    value_t m_type;
    value_union m_value;

    void destroy() {
        switch (m_type) {
            case string: delete m_value.string; break;
            case array: delete m_value.array; break;
            case object: delete m_value.object; break;
            default: break;
        }
    }

public:
    json() : m_type(null) {}
    json(std::nullptr_t) : m_type(null) {}
    json(bool b) : m_type(boolean) { m_value.boolean = b; }
    json(int i) : m_type(number_integer) { m_value.integer = i; }
    json(long long i) : m_type(number_integer) { m_value.integer = i; }
    json(double f) : m_type(number_float) { m_value.floating = f; }
    json(const char* s) : m_type(string) { m_value.string = new std::string(s); }
    json(const std::string& s) : m_type(string) { m_value.string = new std::string(s); }
    json(std::string&& s) : m_type(string) { m_value.string = new std::string(std::move(s)); }
    json(const std::vector<json>& v) : m_type(array) { m_value.array = new std::vector<json>(v); }
    json(std::vector<json>&& v) : m_type(array) { m_value.array = new std::vector<json>(std::move(v)); }
    json(const std::map<std::string, json>& o) : m_type(object) { m_value.object = new std::map<std::string, json>(o); }
    json(std::map<std::string, json>&& o) : m_type(object) { m_value.object = new std::map<std::string, json>(std::move(o)); }

    json(const json& other) : m_type(other.m_type) {
        switch (m_type) {
            case string: m_value.string = new std::string(*other.m_value.string); break;
            case array: m_value.array = new std::vector<json>(*other.m_value.array); break;
            case object: m_value.object = new std::map<std::string, json>(*other.m_value.object); break;
            case boolean: m_value.boolean = other.m_value.boolean; break;
            case number_integer: m_value.integer = other.m_value.integer; break;
            case number_float: m_value.floating = other.m_value.floating; break;
            default: break;
        }
    }

    json(json&& other) noexcept : m_type(other.m_type), m_value(other.m_value) {
        other.m_type = null;
    }

    ~json() { destroy(); }

    json& operator=(const json& other) {
        if (this != &other) {
            destroy();
            m_type = other.m_type;
            switch (m_type) {
                case string: m_value.string = new std::string(*other.m_value.string); break;
                case array: m_value.array = new std::vector<json>(*other.m_value.array); break;
                case object: m_value.object = new std::map<std::string, json>(*other.m_value.object); break;
                case boolean: m_value.boolean = other.m_value.boolean; break;
                case number_integer: m_value.integer = other.m_value.integer; break;
                case number_float: m_value.floating = other.m_value.floating; break;
                default: break;
            }
        }
        return *this;
    }

    json& operator=(json&& other) noexcept {
        if (this != &other) {
            destroy();
            m_type = other.m_type;
            m_value = other.m_value;
            other.m_type = null;
        }
        return *this;
    }

    value_t type() const { return m_type; }
    bool is_null() const { return m_type == null; }
    bool is_boolean() const { return m_type == boolean; }
    bool is_number() const { return m_type == number_integer || m_type == number_float; }
    bool is_number_integer() const { return m_type == number_integer; }
    bool is_number_float() const { return m_type == number_float; }
    bool is_string() const { return m_type == string; }
    bool is_array() const { return m_type == array; }
    bool is_object() const { return m_type == object; }

    bool get<bool>() const { if (m_type != boolean) throw std::runtime_error("type error"); return m_value.boolean; }
    int get<int>() const { if (m_type == number_integer) return static_cast<int>(m_value.integer); if (m_type == number_float) return static_cast<int>(m_value.floating); throw std::runtime_error("type error"); }
    long long get<long long>() const { if (m_type == number_integer) return m_value.integer; if (m_type == number_float) return static_cast<long long>(m_value.floating); throw std::runtime_error("type error"); }
    double get<double>() const { if (m_type == number_integer) return static_cast<double>(m_value.integer); if (m_type == number_float) return m_value.floating; throw std::runtime_error("type error"); }
    const std::string& get<std::string>() const { if (m_type != string) throw std::runtime_error("type error"); return *m_value.string; }
    std::string& get_ref<std::string>() { if (m_type != string) throw std::runtime_error("type error"); return *m_value.string; }
    const std::vector<json>& get<std::vector<json>>() const { if (m_type != array) throw std::runtime_error("type error"); return *m_value.array; }
    std::vector<json>& get_ref<std::vector<json>>() { if (m_type != array) throw std::runtime_error("type error"); return *m_value.array; }
    const std::map<std::string, json>& get<std::map<std::string, json>>() const { if (m_type != object) throw std::runtime_error("type error"); return *m_value.object; }
    std::map<std::string, json>& get_ref<std::map<std::string, json>>() { if (m_type != object) throw std::runtime_error("type error"); return *m_value.object; }

    template<typename T>
    T value(const std::string& key, T default_val) const {
        if (m_type != object) return default_val;
        auto it = m_value.object->find(key);
        if (it == m_value.object->end()) return default_val;
        try {
            return it->second.get<T>();
        } catch (...) {
            return default_val;
        }
    }

    json& operator[](const std::string& key) {
        if (m_type == null) {
            m_type = object;
            m_value.object = new std::map<std::string, json>();
        }
        if (m_type != object) throw std::runtime_error("type error");
        return (*m_value.object)[key];
    }

    const json& operator[](const std::string& key) const {
        if (m_type != object) throw std::runtime_error("type error");
        return m_value.object->at(key);
    }

    json& operator[](size_t idx) {
        if (m_type == null) {
            m_type = array;
            m_value.array = new std::vector<json>();
        }
        if (m_type != array) throw std::runtime_error("type error");
        if (idx >= m_value.array->size()) {
            m_value.array->resize(idx + 1);
        }
        return (*m_value.array)[idx];
    }

    const json& operator[](size_t idx) const {
        if (m_type != array) throw std::runtime_error("type error");
        return (*m_value.array)[idx];
    }

    size_t size() const {
        switch (m_type) {
            case array: return m_value.array->size();
            case object: return m_value.object->size();
            case string: return m_value.string->size();
            default: return 0;
        }
    }

    bool contains(const std::string& key) const {
        if (m_type != object) return false;
        return m_value.object->find(key) != m_value.object->end();
    }

    void push_back(const json& val) {
        if (m_type == null) {
            m_type = array;
            m_value.array = new std::vector<json>();
        }
        if (m_type != array) throw std::runtime_error("type error");
        m_value.array->push_back(val);
    }

    void push_back(json&& val) {
        if (m_type == null) {
            m_type = array;
            m_value.array = new std::vector<json>();
        }
        if (m_type != array) throw std::runtime_error("type error");
        m_value.array->push_back(std::move(val));
    }

    std::string dump() const {
        std::ostringstream oss;
        dump_to_stream(oss);
        return oss.str();
    }

    void dump_to_stream(std::ostream& os) const {
        switch (m_type) {
            case null:
                os << "null";
                break;
            case boolean:
                os << (m_value.boolean ? "true" : "false");
                break;
            case number_integer:
                os << m_value.integer;
                break;
            case number_float:
                os << m_value.floating;
                break;
            case string:
                os << '"';
                for (char c : *m_value.string) {
                    if (c == '"' || c == '\\') os << '\\';
                    if (c == '\n') os << "\\n";
                    else if (c == '\t') os << "\\t";
                    else if (c == '\r') os << "\\r";
                    else os << c;
                }
                os << '"';
                break;
            case array:
                os << '[';
                for (size_t i = 0; i < m_value.array->size(); ++i) {
                    if (i > 0) os << ',';
                    (*m_value.array)[i].dump_to_stream(os);
                }
                os << ']';
                break;
            case object:
                os << '{';
                bool first = true;
                for (const auto& pair : *m_value.object) {
                    if (!first) os << ',';
                    first = false;
                    os << '"' << pair.first << "\":";
                    pair.second.dump_to_stream(os);
                }
                os << '}';
                break;
        }
    }

    static json parse(const std::string& s) {
        size_t pos = 0;
        return parse_internal(s, pos);
    }

private:
    static void skip_whitespace(const std::string& s, size_t& pos) {
        while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) {
            ++pos;
        }
    }

    static json parse_internal(const std::string& s, size_t& pos) {
        skip_whitespace(s, pos);
        if (pos >= s.size()) throw std::runtime_error("unexpected end");

        char c = s[pos];
        if (c == 'n') {
            if (s.compare(pos, 4, "null") == 0) {
                pos += 4;
                return json();
            }
        } else if (c == 't') {
            if (s.compare(pos, 4, "true") == 0) {
                pos += 4;
                return json(true);
            }
        } else if (c == 'f') {
            if (s.compare(pos, 5, "false") == 0) {
                pos += 5;
                return json(false);
            }
        } else if (c == '"') {
            return parse_string(s, pos);
        } else if (c == '[') {
            return parse_array(s, pos);
        } else if (c == '{') {
            return parse_object(s, pos);
        } else if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parse_number(s, pos);
        }
        throw std::runtime_error("invalid json");
    }

    static json parse_string(const std::string& s, size_t& pos) {
        ++pos;
        std::string result;
        while (pos < s.size() && s[pos] != '"') {
            if (s[pos] == '\\' && pos + 1 < s.size()) {
                ++pos;
                switch (s[pos]) {
                    case 'n': result += '\n'; break;
                    case 't': result += '\t'; break;
                    case 'r': result += '\r'; break;
                    case '"': result += '"'; break;
                    case '\\': result += '\\'; break;
                    default: result += s[pos];
                }
            } else {
                result += s[pos];
            }
            ++pos;
        }
        if (pos >= s.size()) throw std::runtime_error("unterminated string");
        ++pos;
        return json(result);
    }

    static json parse_array(const std::string& s, size_t& pos) {
        ++pos;
        std::vector<json> result;
        skip_whitespace(s, pos);
        if (pos < s.size() && s[pos] == ']') {
            ++pos;
            return json(result);
        }
        while (pos < s.size()) {
            result.push_back(parse_internal(s, pos));
            skip_whitespace(s, pos);
            if (pos < s.size() && s[pos] == ',') {
                ++pos;
                skip_whitespace(s, pos);
            } else if (pos < s.size() && s[pos] == ']') {
                ++pos;
                return json(result);
            } else {
                throw std::runtime_error("invalid array");
            }
        }
        throw std::runtime_error("unterminated array");
    }

    static json parse_object(const std::string& s, size_t& pos) {
        ++pos;
        std::map<std::string, json> result;
        skip_whitespace(s, pos);
        if (pos < s.size() && s[pos] == '}') {
            ++pos;
            return json(result);
        }
        while (pos < s.size()) {
            skip_whitespace(s, pos);
            if (pos >= s.size() || s[pos] != '"') throw std::runtime_error("expected key");
            json key = parse_string(s, pos);
            skip_whitespace(s, pos);
            if (pos >= s.size() || s[pos] != ':') throw std::runtime_error("expected colon");
            ++pos;
            json value = parse_internal(s, pos);
            result[key.get<std::string>()] = std::move(value);
            skip_whitespace(s, pos);
            if (pos < s.size() && s[pos] == ',') {
                ++pos;
            } else if (pos < s.size() && s[pos] == '}') {
                ++pos;
                return json(result);
            } else {
                throw std::runtime_error("invalid object");
            }
        }
        throw std::runtime_error("unterminated object");
    }

    static json parse_number(const std::string& s, size_t& pos) {
        size_t start = pos;
        bool is_float = false;
        if (s[pos] == '-') ++pos;
        while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
        if (pos < s.size() && s[pos] == '.') {
            is_float = true;
            ++pos;
            while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
        }
        if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E')) {
            is_float = true;
            ++pos;
            if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) ++pos;
            while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
        }
        std::string num = s.substr(start, pos - start);
        if (is_float) {
            return json(std::stod(num));
        } else {
            return json(std::stoll(num));
        }
    }
};

inline std::ostream& operator<<(std::ostream& os, const json& j) {
    j.dump_to_stream(os);
    return os;
}

}

#endif

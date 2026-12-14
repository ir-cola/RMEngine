#include "core/shader/ShaderParams.h"

#include <charconv>
#include <format>
#include <vector>

namespace rm::shader {

namespace {

bool ParseFloat(std::string_view s, float& out) {
    s = Trim(s);
    if (s == "true" || s == "false") {
        out = s == "true" ? 1.f : 0.f;
        return true;
    }
    if (!s.empty() && s.front() == '+') s.remove_prefix(1);
    if (!s.empty() && (s.back() == 'f' || s.back() == 'F')) s.remove_suffix(1);
    if (s.empty()) return false;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc() && r.ptr == s.data() + s.size();
}

// "1, 2, 3" / "(1, 2, 3)" / "float3(1, 2, 3)" / "{1, 2, 3}" -> 数値。
bool ParseValues(std::string_view s, std::vector<float>& out) {
    s = Trim(s);
    if (const size_t open = s.find_first_of("({"); open != std::string_view::npos) {
        const char close = s[open] == '(' ? ')' : '}';
        if (s.empty() || s.back() != close) return false;
        s = s.substr(open + 1, s.size() - open - 2);
    }
    out.clear();
    while (true) {
        const size_t comma = s.find(',');
        float v = 0;
        if (!ParseFloat(s.substr(0, comma), v)) return false;
        out.push_back(v);
        if (comma == std::string_view::npos) break;
        s.remove_prefix(comma + 1);
    }
    return true;
}

bool TypeOf(std::string_view t, bool textures, ParamType& out) {
    static constexpr std::pair<std::string_view, ParamType> kTypes[] = {
        {"float", ParamType::Float}, {"float2", ParamType::Float2}, {"float3", ParamType::Float3},         {"float4", ParamType::Float4},
        {"color", ParamType::Color}, {"int", ParamType::Int},       {"bool", ParamType::Bool},             {"texture", ParamType::Texture},
        {"texture_data", ParamType::DataTexture},
    };
    for (const auto& [name, type] : kTypes) {
        if (t == name && (textures || !IsTexture(type))) {
            out = type;
            return true;
        }
    }
    return false;
}

}  // namespace

int Components(ParamType type) {
    switch (type) {
        case ParamType::Float2: return 2;
        case ParamType::Float3: return 3;
        case ParamType::Float4:
        case ParamType::Color: return 4;
        case ParamType::Texture:
        case ParamType::DataTexture: return 0;
        default: return 1;
    }
}

bool IsTexture(ParamType type) { return type == ParamType::Texture || type == ParamType::DataTexture; }

const char* HlslType(ParamType type) {
    switch (type) {
        case ParamType::Float: return "float";
        case ParamType::Float2: return "float2";
        case ParamType::Float3: return "float3";
        case ParamType::Float4:
        case ParamType::Color: return "float4";
        case ParamType::Int: return "int";
        case ParamType::Bool: return "bool";
        case ParamType::Texture:
        case ParamType::DataTexture: return "Texture2D";
    }
    return "float";
}

std::string LoadFrom(ParamType type, std::string_view p) {
    switch (type) {
        case ParamType::Float: return std::format("{}.x", p);
        case ParamType::Float2: return std::format("{}.xy", p);
        case ParamType::Float3: return std::format("{}.xyz", p);
        case ParamType::Float4:
        case ParamType::Color: return std::string(p);
        case ParamType::Int: return std::format("(int)round({}.x)", p);
        case ParamType::Bool: return std::format("({}.x != 0)", p);
        case ParamType::Texture:
        case ParamType::DataTexture: break;
    }
    return "0";
}

ParamProblem ReadParam(std::string_view s, Param& p, bool textures, std::string* detail) {
    auto fail = [&](ParamProblem problem, std::string_view what) {
        if (detail) *detail = std::string(what);
        return problem;
    };
    if (const size_t slash = s.find("//"); slash != std::string_view::npos) {
        p.label = std::string(Trim(s.substr(slash + 2)));
        s = s.substr(0, slash);
    }
    s = Trim(s);
    if (s.empty() || s.back() != ';') return fail(ParamProblem::BadLine, {});
    s = Trim(s.substr(0, s.size() - 1));
    if (!s.empty() && s.back() == ']') {
        const size_t open = s.rfind('[');
        std::vector<float> range;
        if (open == std::string_view::npos || !ParseValues(s.substr(open + 1, s.size() - open - 2), range) || range.size() != 2) {
            return fail(ParamProblem::BadValue, s.substr(open == std::string_view::npos ? 0 : open));
        }
        p.hasRange = true;
        p.min = range[0];
        p.max = range[1];
        s = Trim(s.substr(0, open));
    }
    std::string_view decl = s, value;
    if (const size_t eq = s.find('='); eq != std::string_view::npos) {
        decl = Trim(s.substr(0, eq));
        value = Trim(s.substr(eq + 1));
    }
    const size_t space = decl.find_first_of(" \t");
    const std::string_view type = decl.substr(0, space);
    const std::string_view name = space == std::string_view::npos ? std::string_view() : Trim(decl.substr(space));
    if (!TypeOf(type, textures, p.type)) return fail(ParamProblem::UnknownType, type);
    if (!IsName(name)) return fail(ParamProblem::BadName, name);
    const int n = Components(p.type);
    if (p.type == ParamType::Color) p.value = {1, 1, 1, 1};
    if (!value.empty()) {
        std::vector<float> v;
        if (n == 0 || !ParseValues(value, v) || (v.size() != 1 && static_cast<int>(v.size()) != n)) return fail(ParamProblem::BadValue, value);
        for (int i = 0; i < n; ++i) p.value[static_cast<size_t>(i)] = v.size() == 1 ? v[0] : v[static_cast<size_t>(i)];
    }
    p.name = std::string(name);
    return ParamProblem::None;
}

std::string_view Trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

bool StartsWithWord(std::string_view s, std::string_view word) {
    return s.size() > word.size() && s.substr(0, word.size()) == word && (s[word.size()] == ' ' || s[word.size()] == '\t');
}

bool IsName(std::string_view s) {
    if (s.empty() || (s[0] >= '0' && s[0] <= '9')) return false;
    for (const char c : s) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

std::string WithoutComments(std::string_view code) {
    std::string out;
    out.reserve(code.size());
    for (size_t i = 0; i < code.size();) {
        if (code.compare(i, 2, "//") == 0) {
            i = code.find('\n', i);
            if (i == std::string_view::npos) break;
        } else if (code.compare(i, 2, "/*") == 0) {
            const size_t end = code.find("*/", i + 2);
            if (end == std::string_view::npos) break;
            out.push_back(' ');
            i = end + 2;
        } else {
            out.push_back(code[i++]);
        }
    }
    return out;
}

}  // namespace rm::shader

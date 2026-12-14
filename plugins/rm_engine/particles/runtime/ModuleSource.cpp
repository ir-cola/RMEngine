#include "rm_engine/particles/runtime/ModuleSource.h"

#include <algorithm>
#include <format>
#include <regex>

namespace rm::particles {

namespace {

using shader::IsName;
using shader::StartsWithWord;
using shader::Trim;
using shader::WithoutComments;

}  // namespace

std::string Message(const ModuleError& e) {
    std::string where = e.line > 0 ? std::format("{} 行目: ", e.line) : std::string();
    switch (e.kind) {
        case ModuleErrorKind::BadLine: return where + "この行を読めません (param 型 名前 = 値; / attr 型 名前; / module \"名前\")";
        case ModuleErrorKind::UnknownType: return where + std::format("「{}」という型はありません", e.detail);
        case ModuleErrorKind::BadName: return where + std::format("「{}」は名前に使えません (英字・数字・_ で、数字から始めない)", e.detail);
        case ModuleErrorKind::SameName: return where + std::format("「{}」が 2 つあります", e.detail);
        case ModuleErrorKind::BadValue: return where + std::format("値「{}」を読めません", e.detail);
        case ModuleErrorKind::NoFunction: return where + "Spawn も Update もありません (どちらかを書きます)";
    }
    return where;
}

ModuleSource ParseModule(std::string_view text) {
    ModuleSource m;
    int lineNo = 0;
    auto error = [&](ModuleErrorKind kind, std::string detail = {}) { m.errors.push_back({lineNo, kind, std::move(detail)}); };
    auto taken = [&](std::string_view name) {
        for (const auto& p : m.params) {
            if (p.name == name) return true;
        }
        for (const auto& a : m.attrs) {
            if (a.name == name) return true;
        }
        return false;
    };
    size_t at = 0;
    while (at <= text.size()) {
        const size_t end = text.find('\n', at);
        const std::string_view raw = text.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at);
        ++lineNo;
        const std::string_view line = Trim(raw);
        bool ours = true;
        if (StartsWithWord(line, "module")) {
            const std::string_view rest = Trim(line.substr(6));
            if (rest.size() >= 2 && rest.front() == '"' && rest.back() == '"') m.title = std::string(rest.substr(1, rest.size() - 2));
            else error(ModuleErrorKind::BadLine);
        } else if (StartsWithWord(line, "param")) {
            ModuleParam p;
            p.line = lineNo;
            std::string detail;
            switch (shader::ReadParam(line.substr(5), p, false, &detail)) {
                case shader::ParamProblem::None:
                    if (taken(p.name)) error(ModuleErrorKind::SameName, p.name);
                    else m.params.push_back(std::move(p));
                    break;
                case shader::ParamProblem::BadLine: error(ModuleErrorKind::BadLine); break;
                case shader::ParamProblem::UnknownType: error(ModuleErrorKind::UnknownType, detail); break;
                case shader::ParamProblem::BadName: error(ModuleErrorKind::BadName, detail); break;
                case shader::ParamProblem::BadValue: error(ModuleErrorKind::BadValue, detail); break;
            }
        } else if (StartsWithWord(line, "attr")) {
            std::string_view s = line.substr(4);
            if (const size_t slash = s.find("//"); slash != std::string_view::npos) s = s.substr(0, slash);
            s = Trim(s);
            if (s.empty() || s.back() != ';') {
                error(ModuleErrorKind::BadLine);
            } else {
                s = Trim(s.substr(0, s.size() - 1));
                const size_t space = s.find_first_of(" \t");
                const std::string_view type = s.substr(0, space);
                const std::string_view name = space == std::string_view::npos ? std::string_view() : Trim(s.substr(space));
                static constexpr std::string_view kTypes[] = {"float", "float2", "float3", "float4", "int", "uint"};
                if (std::find(std::begin(kTypes), std::end(kTypes), type) == std::end(kTypes)) error(ModuleErrorKind::UnknownType, std::string(type));
                else if (!IsName(name)) error(ModuleErrorKind::BadName, std::string(name));
                else if (taken(name)) error(ModuleErrorKind::SameName, std::string(name));
                else m.attrs.push_back({std::string(name), std::string(type), lineNo});
            }
        } else {
            ours = false;
        }
        if (!ours) m.code.append(raw);
        if (end == std::string_view::npos) break;
        m.code.push_back('\n');
        at = end + 1;
    }
    static const std::regex kSpawn(R"(\bvoid\s+Spawn\s*\()"), kUpdate(R"(\bvoid\s+Update\s*\()");
    const std::string written = WithoutComments(m.code);
    m.hasSpawn = std::regex_search(written, kSpawn);
    m.hasUpdate = std::regex_search(written, kUpdate);
    if (!m.hasSpawn && !m.hasUpdate) {
        lineNo = 0;
        error(ModuleErrorKind::NoFunction);
    }
    return m;
}

const ModuleParam* FindParam(const ModuleSource& m, std::string_view name) {
    for (const auto& p : m.params) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

}  // namespace rm::particles

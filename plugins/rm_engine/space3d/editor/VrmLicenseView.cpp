#include "rm_engine/space3d/editor/VrmLicenseView.h"

#include "base/Utf.h"
#include "editor/lang/Lang.h"
#include "rm_engine/space3d/runtime/Vrm.h"

#include <array>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <memory>
#include <optional>
#include <vector>

namespace rm::space3d {

namespace {

// .vrm / .glb の利用条件。読めない・VRM でない: nullopt。絵と頂点は読まない (JSON のチャンクまで)。
std::optional<VrmLicense> ReadLicenseFile(const std::filesystem::path& file) {
    std::string ext = PathToUtf8(file.extension());
    for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (ext != kVrmExtension && ext != ".glb") return std::nullopt;
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    std::array<uint8_t, 20> head{};
    in.read(reinterpret_cast<char*>(head.data()), head.size());
    if (in.gcount() != static_cast<std::streamsize>(head.size())) return std::nullopt;
    const size_t end = GlbJsonEnd(head);
    if (end <= head.size()) return std::nullopt;
    std::vector<uint8_t> bytes(end);
    in.seekg(0);
    in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(end));
    if (in.gcount() != static_cast<std::streamsize>(end)) return std::nullopt;
    return ReadVrmLicense(bytes);
}

}  // namespace

std::function<std::vector<editor::InspectBlock>()> OpenVrmLicense(const editor::AssetImportAccess& access) {
    const std::filesystem::path file = access.file ? access.file() : std::filesystem::path{};
    auto license = file.empty() ? std::nullopt : ReadLicenseFile(file);
    if (!license) return {};
    auto held = std::make_shared<VrmLicense>(std::move(*license));
    return [held] {
        editor::InspectBlock b;
        b.type = &reflect::TypeOf<VrmLicense>();
        b.resolve = [held] { return reflect::EditTarget{held.get(), nullptr}; };
        b.title = editor::Tr(L"VRM の利用条件");
        b.note = editor::Tr(L"モデルの作者が決めた条件です。守るのは使う人です");
        b.readOnly = true;
        return std::vector<editor::InspectBlock>{std::move(b)};
    };
}

}  // namespace rm::space3d

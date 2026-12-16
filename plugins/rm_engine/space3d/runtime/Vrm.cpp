// VRM: Vrm.h を見ること。

#include "rm_engine/space3d/runtime/Vrm.h"

#include "rm_engine/space3d/runtime/Mesh.h"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace rm::space3d {

namespace {

constexpr uint32_t kGlb = 0x46546C67;   // "glTF"
constexpr uint32_t kJson = 0x4E4F534A;  // "JSON"

uint32_t U32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

float Num(const json::Value& v, float def) { return v.IsNumber() ? static_cast<float>(v.AsDouble(def)) : def; }

// [r, g, b(, a)] の色。`screen`: 画面の色 (sRGB) として書いてある -> 線形へ。
Color ColorOf(const json::Value& v, Color def, bool screen) {
    if (!v.IsArray() || v.Size() < 3) return def;
    Color c{Num(v.At(0), def.r), Num(v.At(1), def.g), Num(v.At(2), def.b), 1};
    if (screen) c = {ScreenToLinear(std::clamp(c.r, 0.f, 1.f)), ScreenToLinear(std::clamp(c.g, 0.f, 1.f)), ScreenToLinear(std::clamp(c.b, 0.f, 1.f)), 1};
    return c;
}

VrmAllow AllowOf(const json::Value& v, bool def) { return v.AsBool(def) ? VrmAllow::Allow : VrmAllow::Disallow; }
VrmAllow AllowName(const std::string& s) { return s == "Allow" ? VrmAllow::Allow : s == "Disallow" ? VrmAllow::Disallow : VrmAllow::Unknown; }

}  // namespace

std::optional<VrmLicense> VrmLicenseOf(const json::Value& doc) {
    const json::Value& ext = doc.Get("extensions");
    VrmLicense l;
    if (const json::Value* vrm = ext.Find("VRMC_vrm"); vrm && vrm->IsObject()) {
        // VRM 1.0: 書いていない欄は仕様の既定 (許さない側)。
        const json::Value& m = vrm->Get("meta");
        l.spec = vrm->Get("specVersion").AsString();
        if (l.spec.empty()) l.spec = "1.0";
        l.name = m.Get("name").AsString();
        l.version = m.Get("version").AsString();
        for (const json::Value& a : m.Get("authors").Items()) {
            if (!l.authors.empty()) l.authors += ", ";
            l.authors += a.AsString();
        }
        l.copyright = m.Get("copyrightInformation").AsString();
        l.contact = m.Get("contactInformation").AsString();
        const std::string& who = m.Get("avatarPermission").AsString();
        l.avatar = who == "everyone" ? VrmWho::Everyone : who == "onlySeparatelyLicensedPerson" ? VrmWho::Licensed : VrmWho::OnlyAuthor;
        l.violent = AllowOf(m.Get("allowExcessivelyViolentUsage"), false);
        l.sexual = AllowOf(m.Get("allowExcessivelySexualUsage"), false);
        const std::string& use = m.Get("commercialUsage").AsString();
        l.commercial = use == "corporation" ? VrmCommercial::Corporation : use == "personalProfit" ? VrmCommercial::PersonalProfit : VrmCommercial::PersonalNonProfit;
        l.political = AllowOf(m.Get("allowPoliticalOrReligiousUsage"), false);
        l.antisocial = AllowOf(m.Get("allowAntisocialOrHateUsage"), false);
        l.credit = m.Get("creditNotation").AsString() == "unnecessary" ? VrmCredit::Unnecessary : VrmCredit::Required;
        l.redistribution = AllowOf(m.Get("allowRedistribution"), false);
        const std::string& mod = m.Get("modification").AsString();
        l.modification = mod == "allowModificationRedistribution" ? VrmModification::AllowRedistribution
                         : mod == "allowModification"             ? VrmModification::Allow
                                                                  : VrmModification::Prohibited;
        l.licenseUrl = m.Get("licenseUrl").AsString();
        l.otherUrl = m.Get("otherLicenseUrl").AsString();
        return l;
    }
    if (const json::Value* v0 = ext.Find("VRM"); v0 && v0->IsObject()) {
        // VRM 0.x: 無い欄は「書いていない」。ライセンスの名前 (CC など) から分かる欄はそこから。
        const json::Value& m = v0->Get("meta");
        l.spec = "0.x";
        l.name = m.Get("title").AsString();
        l.version = m.Get("version").AsString();
        l.authors = m.Get("author").AsString();
        l.contact = m.Get("contactInformation").AsString();
        const std::string& who = m.Get("allowedUserName").AsString();
        l.avatar = who == "Everyone" ? VrmWho::Everyone : who == "ExplicitlyLicensedPerson" ? VrmWho::Licensed : who == "OnlyAuthor" ? VrmWho::OnlyAuthor : VrmWho::Unknown;
        l.violent = AllowName(m.Get("violentUssageName").AsString());  // (VRM 0.x の綴りのまま)
        l.sexual = AllowName(m.Get("sexualUssageName").AsString());
        const VrmAllow commercial = AllowName(m.Get("commercialUssageName").AsString());
        l.commercial = commercial == VrmAllow::Allow ? VrmCommercial::Corporation : commercial == VrmAllow::Disallow ? VrmCommercial::PersonalNonProfit : VrmCommercial::Unknown;
        l.license = m.Get("licenseName").AsString();
        const std::string_view name = l.license;
        if (name == "Redistribution_Prohibited") {
            l.redistribution = VrmAllow::Disallow;
        } else if (name == "CC0" || name.starts_with("CC_BY")) {
            l.redistribution = VrmAllow::Allow;
            l.credit = name == "CC0" ? VrmCredit::Unnecessary : VrmCredit::Required;
            l.modification = name.find("_ND") != std::string_view::npos ? VrmModification::Prohibited : VrmModification::AllowRedistribution;
        }
        l.licenseUrl = m.Get("otherLicenseUrl").AsString();
        l.otherUrl = m.Get("otherPermissionUrl").AsString();
        return l;
    }
    return std::nullopt;
}

size_t GlbJsonEnd(std::span<const uint8_t> first20) {
    if (first20.size() < 20 || U32(first20.data()) != kGlb || U32(first20.data() + 16) != kJson) return 0;
    return 20 + static_cast<size_t>(U32(first20.data() + 12));
}

std::optional<VrmLicense> ReadVrmLicense(std::span<const uint8_t> bytes) {
    std::string_view text;
    if (bytes.size() >= 4 && U32(bytes.data()) == kGlb) {
        const size_t end = GlbJsonEnd(bytes);
        if (end == 0 || end > bytes.size()) return std::nullopt;
        text = {reinterpret_cast<const char*>(bytes.data() + 20), end - 20};
    } else {
        text = {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    }
    const auto doc = json::Parse(text);
    if (!doc || !doc->IsObject()) return std::nullopt;
    return VrmLicenseOf(*doc);
}

// VRM 1.0 の MToon (色は線形):
//   影の色 shadeColorFactor (x 色の絵: shadeMultiplyTexture の代わり)・影の境目と ぼかし: MToon は dot(N, L) + shadingShiftFactor を
//   -1 + shadingToonyFactor .. 1 - shadingToonyFactor で段にする -> h (= dot x 0.5 + 0.5) では 境目 (1 - shift) / 2・ぼかし (1 - toony) / 2
//   リム parametricRimColorFactor・FresnelPower・Lift (ぼかし 1 = MToon と同じなめらかさ。逆光で強めない: ふだんも逆光も 1)・
//   rimLightingMixFactor が半分より大きい: 影の側には出さない
//   輪郭線 outlineWidthMode (worldCoordinates: メートル / screenCoordinates: 絵の高さの割合)・Factor・outlineColorFactor・
//   outlineLightingMixFactor
ToonLook ToonFromMtoon1(const json::Value& m) {
    ToonLook t;
    t.on = true;
    t.shade = ColorOf(m.Get("shadeColorFactor"), {0, 0, 0, 1}, false);
    const float shift = Num(m.Get("shadingShiftFactor"), 0.f);
    const float toony = std::clamp(Num(m.Get("shadingToonyFactor"), 0.9f), 0.f, 1.f);
    t.edge = std::clamp((1 - shift) * 0.5f, 0.f, 1.f);
    t.feather = (1 - toony) * 0.5f;
    t.rim = ColorOf(m.Get("parametricRimColorFactor"), {0, 0, 0, 1}, false);
    t.rimPower = std::max(Num(m.Get("parametricRimFresnelPowerFactor"), 5.f), 0.f);
    t.rimLift = Num(m.Get("parametricRimLiftFactor"), 0.f);
    t.rimSoft = 1.f;
    t.rimUsual = t.rimBack = 1.f;
    t.rimInShadow = Num(m.Get("rimLightingMixFactor"), 1.f) < 0.5f;
    const std::string& mode = m.Get("outlineWidthMode").AsString();
    t.outline = mode == "worldCoordinates" ? ToonOutline::World : mode == "screenCoordinates" ? ToonOutline::Screen : ToonOutline::None;
    t.outlineWidth = std::max(Num(m.Get("outlineWidthFactor"), 0.f), 0.f);
    t.outlineColor = ColorOf(m.Get("outlineColorFactor"), {0, 0, 0, 1}, false);
    t.outlineLight = std::clamp(Num(m.Get("outlineLightingMixFactor"), 1.f), 0.f, 1.f);
    return t;
}

// VRM 0.x の MToon (Unity のマテリアルの数。色は画面の色):
//   _ShadeColor・_ShadeShift / _ShadeToony (dot(N, L) を _ShadeShift .. _ShadeShift + 1 - _ShadeToony で段にする -> h では
//   境目 (shift + 1) / 2 + (1 - toony) / 4・ぼかし (1 - toony) / 4)・_RimColor・_RimFresnelPower・_RimLift・_RimLightingMix・
//   _OutlineWidthMode (0 なし・1 世界・2 画面)・_OutlineWidth (世界: cm / 画面: 絵の高さの %)・_OutlineColor・_OutlineLightingMix
ToonLook ToonFromMtoon0(const json::Value& p) {
    ToonLook t;
    if (p.Get("shader").AsString() != "VRM/MToon") return t;
    const json::Value& f = p.Get("floatProperties");
    const json::Value& v = p.Get("vectorProperties");
    t.on = true;
    t.shade = ColorOf(v.Get("_ShadeColor"), {0.97f, 0.81f, 0.86f, 1}, true);
    const float shift = Num(f.Get("_ShadeShift"), 0.f);
    const float toony = std::clamp(Num(f.Get("_ShadeToony"), 0.9f), 0.f, 1.f);
    t.edge = std::clamp((shift + 1) * 0.5f + (1 - toony) * 0.25f, 0.f, 1.f);
    t.feather = (1 - toony) * 0.25f;
    t.rim = ColorOf(v.Get("_RimColor"), {0, 0, 0, 1}, true);
    t.rimPower = std::max(Num(f.Get("_RimFresnelPower"), 1.f), 0.f);
    t.rimLift = Num(f.Get("_RimLift"), 0.f);
    t.rimSoft = 1.f;
    t.rimUsual = t.rimBack = 1.f;
    t.rimInShadow = Num(f.Get("_RimLightingMix"), 0.f) < 0.5f;
    const int mode = static_cast<int>(Num(f.Get("_OutlineWidthMode"), 0.f) + 0.5f);
    t.outline = mode == 1 ? ToonOutline::World : mode == 2 ? ToonOutline::Screen : ToonOutline::None;
    t.outlineWidth = std::max(Num(f.Get("_OutlineWidth"), 0.f), 0.f) * 0.01f;
    t.outlineColor = ColorOf(v.Get("_OutlineColor"), {0, 0, 0, 1}, true);
    t.outlineLight = std::clamp(Num(f.Get("_OutlineLightingMix"), 1.f), 0.f, 1.f);
    return t;
}

}  // namespace rm::space3d

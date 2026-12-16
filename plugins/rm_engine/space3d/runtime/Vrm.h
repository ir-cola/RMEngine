#pragma once
// 3D 空間: VRM (VRoid などの人型のアニメ調のモデル。glTF の拡張。docs/TOON.md 7-b)。.vrm は .glb として読む (Mesh.h の
// ParseMesh)。その上で:
//
//   利用条件   VRM 1.0 の extensions.VRMC_vrm.meta / VRM 0.x の extensions.VRM.meta -> VrmLicense。インスペクターに出す
//              (モデルの作者が決めた条件を、使う人が見られるように。守るのは使う人)
//   MToon     VRM 1.0 の materials[].extensions.VRMC_materials_mtoon / VRM 0.x の extensions.VRM.materialProperties
//              (shader "VRM/MToon") -> アニメ塗り (Toon.h の ToonLook)。欄の対応はそれぞれの関数の上に書いてある
//   表情       VRM 1.0 の expressions (preset・custom) / VRM 0.x の blendShapeMaster -> その名前のブレンドシェイプ
//              (Morph.h。表情の形を重みで足したもの)。Mesh.cpp が読む
//
// まだ読まないもの: 視線 (lookAt)・人型の骨の対応 (humanBones)・MToon の影の色の絵 / リムの絵 / MatCap / UV のアニメーション。
// 純粋 (バイト列と JSON だけ)。tests/TestToon.cpp でテストする。

#include "base/Json.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/space3d/runtime/Toon.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace rm::space3d {

inline constexpr char kVrmExtension[] = ".vrm";

RM_ENUM(Label="使ってよい人")
enum class VrmWho {
    RM_ITEM(Label="書いていない") Unknown,
    RM_ITEM(Label="作者だけ") OnlyAuthor,
    RM_ITEM(Label="作者が許した人") Licensed,
    RM_ITEM(Label="だれでも") Everyone,
};
RM_ENUM(Label="よいか")
enum class VrmAllow {
    RM_ITEM(Label="書いていない") Unknown,
    RM_ITEM(Label="よい") Allow,
    RM_ITEM(Label="だめ") Disallow,
};
RM_ENUM(Label="商用")
enum class VrmCommercial {
    RM_ITEM(Label="書いていない") Unknown,
    RM_ITEM(Label="個人で営利でないものだけ") PersonalNonProfit,
    RM_ITEM(Label="個人なら営利もよい") PersonalProfit,
    RM_ITEM(Label="法人もよい") Corporation,
};
RM_ENUM(Label="クレジット表記")
enum class VrmCredit {
    RM_ITEM(Label="書いていない") Unknown,
    RM_ITEM(Label="要る") Required,
    RM_ITEM(Label="要らない") Unnecessary,
};
RM_ENUM(Label="改変")
enum class VrmModification {
    RM_ITEM(Label="書いていない") Unknown,
    RM_ITEM(Label="だめ") Prohibited,
    RM_ITEM(Label="よい") Allow,
    RM_ITEM(Label="よい (改変したものの再配布も)") AllowRedistribution,
};

// VRM の利用条件 (meta)。見せるだけ (インスペクターは読むだけのブロック)。VRM 0.x に無い欄は「書いていない」。
RM_STRUCT(Label="VRM の利用条件")
struct VrmLicense {
    RM_PROPERTY(Edit, Label="VRM の版") std::string spec;  // "1.0" / "0.x"
    RM_PROPERTY(Edit, Label="名前") std::string name;
    RM_PROPERTY(Edit, Label="モデルの版") std::string version;
    RM_PROPERTY(Edit, Label="作者") std::string authors;
    RM_PROPERTY(Edit, Label="著作権") std::string copyright;
    RM_PROPERTY(Edit, Label="連絡先") std::string contact;
    RM_PROPERTY(Edit, Label="アバターとして使ってよい人") VrmWho avatar = VrmWho::Unknown;
    RM_PROPERTY(Edit, Label="暴力的な表現") VrmAllow violent = VrmAllow::Unknown;
    RM_PROPERTY(Edit, Label="性的な表現") VrmAllow sexual = VrmAllow::Unknown;
    RM_PROPERTY(Edit, Label="商用") VrmCommercial commercial = VrmCommercial::Unknown;
    RM_PROPERTY(Edit, Label="政治・宗教") VrmAllow political = VrmAllow::Unknown;
    RM_PROPERTY(Edit, Label="反社会的・憎しみの表現") VrmAllow antisocial = VrmAllow::Unknown;
    RM_PROPERTY(Edit, Label="クレジット表記") VrmCredit credit = VrmCredit::Unknown;
    RM_PROPERTY(Edit, Label="再配布") VrmAllow redistribution = VrmAllow::Unknown;
    RM_PROPERTY(Edit, Label="改変") VrmModification modification = VrmModification::Unknown;
    RM_PROPERTY(Edit, Label="ライセンス") std::string license;  // VRM 0.x の licenseName (CC_BY など)
    RM_PROPERTY(Edit, Label="ライセンスの URL") std::string licenseUrl;
    RM_PROPERTY(Edit, Label="ほかの条件の URL") std::string otherUrl;
};

// glTF の JSON (doc) の VRM の利用条件。VRM でない: nullopt。
std::optional<VrmLicense> VrmLicenseOf(const json::Value& doc);
// .vrm / .glb / .gltf のバイト列の先頭 (GLB は JSON のチャンクまでで足りる: 絵と頂点は読まない) から。VRM でない・読めない: nullopt。
std::optional<VrmLicense> ReadVrmLicense(std::span<const uint8_t> bytes);
// GLB の先頭 20 バイトから、JSON のチャンクの終わりまでのバイト数 (ReadVrmLicense に渡す分)。GLB でない: 0 (全部読む)。
size_t GlbJsonEnd(std::span<const uint8_t> first20);

// MToon -> アニメ塗り。`mtoon`: VRM 1.0 の VRMC_materials_mtoon (色は線形)。
ToonLook ToonFromMtoon1(const json::Value& mtoon);
// `props`: VRM 0.x の materialProperties の 1 つ (floatProperties・vectorProperties。色は画面の色)。shader が
// "VRM/MToon" でない: on でない。
ToonLook ToonFromMtoon0(const json::Value& props);

}  // namespace rm::space3d

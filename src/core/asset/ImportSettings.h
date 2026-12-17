#pragma once
// アセットの読み方 ("取り込みの設定"): その .meta の "import" に、id の隣に保つ -
//   { "guid": "...", "import": { "scale": 0.01, "up": "Z" } }
// ここに RM_STRUCT として 1 回だけ書くので、保存・読み込み・インスペクター・Undo はそれから作られる (憲法 9)。
// 新しいバージョンの "import" の中 (とそのまわり) のキーは、そのまま書き戻す (憲法 6)。
//
// アセットをアセットパネルで選ぶと、エディターがそれを見せ、すぐ .meta を書く。
// アセットを読む人 (プラグイン: 3D モデルのローダー、テクスチャ、2D スプライト) は ReadImport で
// 読み、ChangedAt が動いたらファイルをまた読む (ファイルか .meta が変わった)。
// ゲームも同じ .meta ファイルを読む。

#include "base/Json.h"
#include "core/asset/AssetIndex.h"
#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"

#include <filesystem>
#include <string_view>
#include <system_error>

namespace rm::asset {

// 3D モデルを作ったソフトの座標系 (2026-11-20 から。このエンジンは Y が上・左手系で、右・上・奥が +)。
// 右手系のモデルは、作ったソフトの前 (glTF・Maya: +Z / Blender・3ds Max: -Y) がこのエンジンの前 (+Z) を
// 向くように、左右を反転して読む (0.0.72 から。前は奥を反転していたので、後ろを向いていた)。
// それより前の .meta は、読むときに「前後を反転」を入れ替えて、前と同じ見た目のまま (kModelFrontKey)。
RM_ENUM(Label="座標系")
enum class ModelAxes {
    RM_ITEM(Label="自動 (glTF・OBJ: Y が上・右手系 / FBX: ファイルに書いてある向き)") Auto,
    RM_ITEM(Label="Y が上・右手系 (glTF・Maya・多くの OBJ)") YUpRight,
    RM_ITEM(Label="Z が上・右手系 (Blender・3ds Max)") ZUpRight,
    RM_ITEM(Label="Z が上・左手系 (Unreal)") ZUpLeft,
    RM_ITEM(Label="Y が上・左手系 (Unity・このエンジン)") YUpLeft,
    RM_ITEM(Label="細かく指定") Custom,
};
// モデルの軸の 1 つ (細かく指定するとき)。
RM_ENUM(Label="軸")
enum class AxisDir {
    RM_ITEM(Label="+X") PosX,
    RM_ITEM(Label="-X") NegX,
    RM_ITEM(Label="+Y") PosY,
    RM_ITEM(Label="-Y") NegY,
    RM_ITEM(Label="+Z") PosZ,
    RM_ITEM(Label="-Z") NegZ,
};
RM_ENUM(Label="単位")
enum class ModelUnit {
    RM_ITEM(Label="自動 (FBX: ファイルに書いてある単位 / ほか: m)") Auto,
    RM_ITEM(Label="m") Meter,
    RM_ITEM(Label="cm") Centimeter,
    RM_ITEM(Label="mm") Millimeter,
};

RM_ENUM(Label="圧縮")
enum class TextureCompression {
    RM_ITEM(Label="自動") Auto,
    RM_ITEM(Label="なし") None,
    RM_ITEM(Label="BC1 (不透明な色)") BC1,
    RM_ITEM(Label="BC3 (透明のある色)") BC3,
    RM_ITEM(Label="BC4 (1 チャンネル)") BC4,
    RM_ITEM(Label="BC5 (ノーマルマップ)") BC5,
    RM_ITEM(Label="BC7 (きれいな色と透明)") BC7,
};

RM_STRUCT(Label="3D モデルの取り込み")
struct ModelImport {
    RM_PROPERTY(Edit, Label="座標系", Tooltip="モデルを作ったソフトの座標系。自動で向きがおかしいときは、作ったソフトに合わせて選び直します (選ぶとすぐ読み直します)") ModelAxes axes = ModelAxes::Auto;
    RM_PROPERTY(Edit, Label="上 (+Y) にする軸", Tooltip="モデルのどの軸を上にするか", ShowIf="axes=Custom") AxisDir upAxis = AxisDir::PosY;
    RM_PROPERTY(Edit, Label="奥 (+Z) にする軸", Tooltip="モデルのどの軸を奥にするか (上と同じ向きの軸は選べません: そのときは +Y と -Z)", ShowIf="axes=Custom") AxisDir depthAxis = AxisDir::NegZ;
    RM_PROPERTY(Edit, Label="左手系", Tooltip="入れる: モデルが左手系 (そのまま) / 外す: 右手系 (反転して読む)", ShowIf="axes=Custom") bool leftHanded = false;
    RM_PROPERTY(Edit, Label="前後を反転", Tooltip="Y のまわりに 180 度回して読みます (モデルの前がこのエンジンの前 (+Z) を向くように)") bool turnAround = false;
    RM_PROPERTY(Edit, Label="単位", Tooltip="モデルの 1 が何か。このエンジンの 1 は 1 m") ModelUnit unit = ModelUnit::Auto;
    RM_PROPERTY(Edit, Label="大きさ", Tooltip="読み込んだ形にさらに掛ける倍率", Min=0.0001, Max=10000) float scale = 1;
    RM_PROPERTY(Edit, Label="中の絵の圧縮", Tooltip="モデルの中 (.glb など) の絵を GPU でどの形で持つか。自動: 不透明な色は BC1、透明のある色は BC7、ノーマルマップは BC5") TextureCompression textureCompression = TextureCompression::Auto;
    RM_PROPERTY(Edit, Label="中の絵の大きさの上限 (ピクセル)", Tooltip="モデルの中の絵がこれより大きければ縮めて読みます", Min=16, Max=8192) int textureMaxSize = 4096;
    // 自動の LOD (docs/LOD.md 2-c。2026-12-17)。前の .meta は欄が無いので既定 (オン) になる。
    RM_PROPERTY(Edit, Label="LOD を作る", Tooltip="遠くでは三角形を減らした形 (LOD) で描きます。三角形が 500 より少ないモデルには作りません。ファイルの中に名前が _LOD1・_LOD2 … で終わる形があれば、自動では作らずにそれを使います")
    bool lod = true;
    RM_PROPERTY(Edit, Label="LOD の段の数", Tooltip="作る段の数 (段 1 から順に粗い)", Min=1, Max=3, ShowIf="lod") int lodLevels = 3;
    RM_PROPERTY(Edit, Label="段 1 の三角形の割合", Tooltip="もとの形の三角形の数に対する割合", Min=0.01, Max=1, Step=0.01, ShowIf="lod") float lodRatio1 = 0.5f;
    RM_PROPERTY(Edit, Label="段 2 の三角形の割合", Min=0.01, Max=1, Step=0.01, ShowIf="lod") float lodRatio2 = 0.25f;
    RM_PROPERTY(Edit, Label="段 3 の三角形の割合", Min=0.01, Max=1, Step=0.01, ShowIf="lod") float lodRatio3 = 0.12f;
    RM_PROPERTY(Edit, Label="段 1 に変える大きさ", Tooltip="モデルの画面での高さ (画面の高さに対する割合) がこれより小さくなると段 1 で描きます", Min=0, Max=1, Step=0.01, ShowIf="lod")
    float lodScreen1 = 0.5f;
    RM_PROPERTY(Edit, Label="段 2 に変える大きさ", Min=0, Max=1, Step=0.01, ShowIf="lod") float lodScreen2 = 0.25f;
    RM_PROPERTY(Edit, Label="段 3 に変える大きさ", Min=0, Max=1, Step=0.01, ShowIf="lod") float lodScreen3 = 0.1f;
    RM_PROPERTY(Edit, Label="消す大きさ", Tooltip="画面での高さがこれより小さくなると描きません (影も落としません)。0: 消さない", Min=0, Max=1, Step=0.001) float lodCull = 0;
};

RM_ENUM(Label="ストリーミング")
enum class SoundStream {
    RM_ITEM(Label="自動 (10 秒より長ければ)") Auto,
    RM_ITEM(Label="する (少しずつ解いて流す)") Always,
    RM_ITEM(Label="しない (全部解いて持つ)") Never,
};

// 音 (WAV / OGG / MP3 など)。音プラグイン (rm_engine/audio) が読む - 核が知っているのは
// 設定で、音ではない。
RM_STRUCT(Label="音の取り込み")
struct SoundImport {
    RM_PROPERTY(Edit, Label="音量", Tooltip="この音をいつも何倍の大きさで鳴らすか (音源の部品・スクリプトの音量にさらに掛かります)", Min=0, Max=4, Step=0.01) float volume = 1;
    RM_PROPERTY(Edit, Label="ストリーミング", Tooltip="長い BGM は全部を解かずに少しずつ解いて流します (メモリを使わない)。短い効果音は全部解いて持つ方が速く鳴ります") SoundStream stream = SoundStream::Auto;
    RM_PROPERTY(Edit, Label="ループの始め (秒)", Tooltip="繰り返すとき、終わりからここへ戻ります (イントロの後から繰り返す BGM)", Min=0, Step=0.01) float loopStart = 0;
    RM_PROPERTY(Edit, Label="ループの終わり (秒)", Tooltip="繰り返すとき、ここで始めへ戻ります。0: 音の最後まで", Min=0, Step=0.01) float loopEnd = 0;
    RM_PROPERTY(Edit, Label="字幕の文", Tooltip="この音が鳴ると字幕の帯に「[足音]」のように出す文 (プラグイン「アクセシビリティ」で、遊ぶ人が「音の字幕も出す」をオンにしたとき)。空: 出さない") std::string caption;
    RM_PROPERTY(Edit, Label="誰の音か", Tooltip="字幕の前に付ける名前 (犬・扉 など。空: なし)") std::string captionWho;
};

RM_ENUM(Label="フィルタ")
enum class TextureFilter {
    RM_ITEM(Label="滑らか") Smooth,
    RM_ITEM(Label="くっきり (ドット絵)") Sharp,
};

RM_ENUM(Label="端の扱い")
enum class TextureWrap {
    RM_ITEM(Label="繰り返し") Repeat,
    RM_ITEM(Label="端で止める") Clamp,
    RM_ITEM(Label="鏡のように反転") Mirror,
};

// (2026-11-18 より前は、フィルターは bool の "sharp" だった: MigrateImport が `filter` として読む。)
RM_STRUCT(Label="画像の取り込み")
struct ImageImport {
    RM_PROPERTY(Edit, Label="フィルタ", Tooltip="滑らか: 拡大・縮小をなめらかに / くっきり: 拡大してもぼかさず、ピクセルをそのまま大きくします (ドット絵。3D のテクスチャと 2D のスプライト)") TextureFilter filter = TextureFilter::Smooth;
    RM_PROPERTY(Edit, Label="端の扱い", Tooltip="3D のテクスチャで、UV が 0〜1 の外に出たとき。繰り返し: 絵を並べる / 端で止める: 端の色を伸ばす (1 枚の看板の縁に反対側の色がにじまない) / 鏡のように反転: 並べるたびに裏返す (つなぎ目が目立たない)") TextureWrap wrap = TextureWrap::Repeat;
    RM_PROPERTY(Edit, Label="ミップマップ", Tooltip="半分ずつ小さくした絵を作り、遠くの物に使います (ちらつかない)。いつも近くで同じ大きさに見える絵 (UI など) は外すと、GPU のメモリが約 3 割減ります") bool mipmaps = true;
    RM_PROPERTY(Edit, Label="透明部分を保つ", Tooltip="小さい絵の透明の割合を元の絵とそろえます。葉・草・金網のように透明で切り抜く絵が、遠くで消えたり細ったりしません", ShowIf="mipmaps") bool keepCoverage = false;
    RM_PROPERTY(Edit, Label="切り抜きの境目", Tooltip="透明部分を保つときの境目のアルファ (マテリアルの「切り抜き」の値と同じにします)", Min=0.01, Max=0.99, Step=0.01, ShowIf="mipmaps&keepCoverage") float coverageCutoff = 0.5f;
    RM_PROPERTY(Edit, Label="ミップマップ・ストリーミング", Tooltip="画面での大きさに要る細かさの段だけを GPU に置きます (遠くの物の絵は小さい段だけ)。近づくと細かい段を足します。GPU のメモリが減ります (読み込んだ絵はメモリに残ります)", ShowIf="mipmaps") bool streaming = false;
    RM_PROPERTY(Edit, Label="大きさの上限 (ピクセル)", Tooltip="これより大きい画像は縮めて読みます (GPU のメモリを減らす)。ファイルはそのまま", Min=16, Max=8192) int maxSize = 4096;
    RM_PROPERTY(Edit, Label="圧縮", Tooltip="3D のテクスチャとして GPU でどの形で持つか。自動: 不透明な色は BC1、透明のある色は BC7 (古い GPU では BC3)、ノーマルマップは BC5、1 チャンネルの数は BC4。なし: 圧縮しない (メモリは 4〜8 倍)") TextureCompression compression = TextureCompression::Auto;
};

// アセットの種類の設定の型 (null: 持たない)。
const reflect::TypeDesc* ImportTypeOf(Kind kind);

// 純粋: 古いバージョンが書いた設定を、このバージョンの名前に直す (その場で)。今のところ: 画像の
// "sharp": true/false が "filter": "Sharp"/"Smooth" になる ("filter" がすでにあれば除く)。モデルの
// "up": "Z" が "axes": "ZUpRight" になる ("up" は除く)。
void MigrateImport(json::Value& import);
// .meta の一番上のこの印 (1) は、そのモデルの取り込みの設定が 0.0.72 からの前の向き (右手系の前が +Z) のもの。
// 印の無い .meta (それより前に作った物) は、右手系 (自動・Y が上・右手系・Z が上・右手系) なら
// 「前後を反転」を入れ替えて読む: 同じ見た目のまま (ルートの動きの向きも)。新しい .meta と、設定を書いた .meta には付く
// (印の名前は AssetIndex.h の kModelFrontKey)。
// 印の無い .meta のモデルの取り込みの設定を、今の読み方に直す (純粋)。直したら true。
bool MigrateModelFront(json::Value& import);

// 純粋: .meta のテキストの "import" オブジェクト (なければ空のオブジェクト。移行済み) と、
// それを別のものに替えたテキスト (他のキーは全部残す)。
json::Value ImportInMeta(std::string_view metaText);
std::string MetaWithImport(std::string_view metaText, const json::Value& import);

// ファイル: `file` (アセットのフルパス) の取り込みの設定。"<file>.meta" から読む。
json::Value ReadImportJson(const std::filesystem::path& file);
// それを .meta に書く。.meta がなければ `guid` (アセットの id。分かっていれば) で作る。
// ロックされた・壊れたものには決して上書きしない。False: できなかった。
bool WriteImportJson(const std::filesystem::path& file, const json::Value& import, const std::string& guid = {});
template <class T>
T ReadImport(const std::filesystem::path& file) {
    T t;
    reflect::Load(t, ReadImportJson(file));
    return t;
}
// ファイルとその .meta の時刻の新しいほう: 動いたらアセットをまた読む (設定を変えたら、
// ファイルが変わったのと同じ扱い)。ファイル自体がないときは `ec` が入る。
std::filesystem::file_time_type ChangedAt(const std::filesystem::path& file, std::error_code& ec);

}  // namespace rm::asset

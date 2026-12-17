#pragma once
// 3D 空間 - 書き出すゲーム用に「焼いた」モデル (設計 RME_PLATFORM 5-a: ゲーム用の形に変える。
// glTF / OBJ / FBX のリーダーはゲームには入れない)。書き出しは、モデルをエディターとまったく同じに
// 読み (LoadMeshFile: 取り込みの設定の大きさと上の軸を適用)、その結果をこのエンジン独自の形で
// 書く。ゲームはそれをそのまま GPU に載せる (Renderer::Upload)。純粋 - tests/TestSpace3d.cpp で
// テストする (書いて読み戻すと同じになる)。
//
//   "RMMESH\0\0"  format u32                                     その後にチャンク。各チャンクは tag (4) + size u64 + バイト列
//   BNDS  min, max (float 6 個)
//   VERT  count u32、続いて頂点ごとに position / normal / uv (float 8 個)
//   INDX  count u32、続いてインデックスごとに u32
//   PART  count u32、続いてパーツごとに firstIndex、indexCount u32、material i32
//   MATL  count u32、続いてマテリアルごとに: name、baseColor (4)、alpha u8、alphaCutoff、metallic、roughness、
//         normalScale、emissive (4)、4 枚の絵 (色、金属 / ラフネス、法線、発光) を
//         書き出したゲームのファイルのパスで (空: なし) - 絵は別に焼く (DDS)
//   SHRP  マテリアルごとに 4 バイト: 各絵を最近傍のテクセルで描くか (くっきり: その取り込みの設定)
//   TOON  アニメ塗り (MeshMaterial::toon。どれかのマテリアルがアニメ塗りのときだけ。古いゲームは飛ばしてリアルで描く): count u32
//         (= マテリアルの数)、マテリアルごとに on u8、on なら Toon.h の ToonLook の欄を並びの順に (bool は u8、色は float 4)
// 骨のあるモデル (MeshData::skin。形式 2 から。無ければ書かない):
//   SKEL  count u32、続いて骨ごとに: name、parent i32、位置 (float 3)、回転 (四元数 x y z w: float 4)、大きさ (float 3)
//   SKIN  count u32 (= 頂点の数)、続いて頂点ごとに 骨 u16 x 4、ウェイト u16 x 4 (unorm16)
//   IBND  count u32 (= 骨の数)、続いて骨ごとに逆バインド行列 (float 16。m[列][行] の順)
//   BBOX  count u32 (= 骨の数)、続いて骨ごとに min、max (float 6)
//   SPRG  揺れる骨の設定 (SkinData::springs。あるときだけ): 鎖の数 u32、鎖ごとに name・below u8・数 u32・骨ごとに
//         bone・stiffness・drag・gravity・radius (float)・gravityDir (float 3)。続いて当たりの数 u32・bone・offset (float 3)・radius
// クリップ (MeshData::clips。形式 2 から。無ければ書かない):
//   ANIM  count u32、続いてクリップごとに: name、duration、rate (float)、frames u32、tracks u32、続いて
//         トラックごとに: bone (名前)、位置の数 u32 + float 3 ずつ、回転の数 u32 + float 4 ずつ、大きさの数 u32 + float 3 ずつ
//         (それぞれの数は 0・1・frames のどれか)
//   EVNT  クリップのイベント (どれかのクリップにあるときだけ。ANIM の後): count u32 (= クリップの数)、続いて
//         クリップごとに 数 u32、イベントごとに time (float)、name、number (float)、text
//   ROOT  クリップのルートモーション (形式 3 から。どれかのクリップが使うときだけ。ANIM の後): count u32 (= クリップの数)、
//         続いてクリップごとに enabled u8、bone (名前)、horizontal u8、vertical u8、turn u8
// ブレンドシェイプ (MeshData::morphs。無ければ書かない。古いゲームは飛ばして、顔が動かないだけ):
//   MRPH  count u32、続いて形ごとに: name、初めの重み (float)、数 n u32、n 個の (頂点の番号 u32・位置の差 float 3)、
//         法線の差がある u8、あれば n 個の float 3
//   MANI  クリップの形の重みの曲線 (どれかのクリップにあるときだけ。ANIM の後): count u32 (= クリップの数)、続いて
//         クリップごとに 数 u32、曲線ごとに target (名前)、数 u32 (0・1・frames のどれか) + float ずつ
// 文字 (name) は長さ u32 + UTF-8 のバイト列。
// このバージョンが知らないタグのチャンクは飛ばす (キーの扱い。バイナリデータについての設計の決まりと同じ)。
// 形式の番号は、古いゲームが骨のチャンクを黙って飛ばして休みの姿勢で描かないように上げた (形式 1 も読める)。
// 形式 3 も同じ: 古いゲームが ROOT を飛ばして、根を動かしたまま描かないように (形式 1・2 も読める)。
// 形式 4 (段階 7。docs/ANIMATION.md 7-3):
//   CPAK  圧縮したクリップ (ClipPack.h。ANIM の後): count u32 (= クリップの数)、続いてクリップごとに 数 u32 (0: 圧縮していない・
//         でなければトラックの数)、トラックごとに位置・回転・大きさの列: kind u8 (0 無し・1 同じ値 (float 4)・2 16 ビットの鍵・
//         3 float の鍵)。鍵の列は 数 u32 + 刻み u16 ずつ、続いて 2: lo・step (float 3 ずつ) + u16 x 3 ずつ / 3: float x 3 (回転は 4) ずつ
//   CLPF  別のファイルに焼いたクリップ: count u32、続いて name・path (ゲームの中のパス)。このときモデルには ANIM が無い
// クリップのファイル (.rmclip): "RMCLIP\0\0"  format u32 (kBakedClipFormat)、その後に 1 つのクリップの ANIM (・EVNT・MANI・CPAK・ROOT)。
// 自動の LOD (MeshData::lods。docs/LOD.md。段があるときだけ。古いゲームは飛ばして段 0 だけで描く - 形式は上げない):
//   LODS  count u32 (段の数。kMaxLods まで)、lodCull (float)、続いて段ごとに screenSize (float)、indices の数 u32 + u32 ずつ、
//         parts の数 u32 (= PART の数) + firstIndex、indexCount u32・material i32 ずつ。頂点は段 0 (VERT) と同じ物を指す
// エディターの LOD のキャッシュ (<project>/Cache/Meshes/*.rmlod): "RMLODS\0\0"  format u32 (1)  鍵 u64 (LodCacheKey)、その後に LODS。

#include "rm_engine/space3d/runtime/Mesh.h"
#include "rm_engine/space3d/runtime/TextureSampling.h"

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::space3d {

// 2: 骨 (SKEL SKIN IBND BBOX) とクリップ (ANIM)。3: ルートモーション (ROOT)。4: 圧縮したクリップ (CPAK)・クリップは .rmclip (CLPF)
inline constexpr uint32_t kBakedMeshFormat = 4;
inline constexpr uint32_t kBakedClipFormat = 1;

// マテリアルの 4 枚の絵 (Texture.h のスロット: 色、金属 / ラフネス、法線、発光) をパスで、と、
// それぞれの読み方 (その取り込みの設定: フィルタ・端の扱い・ストリーミング - 各 1 バイト、PackSampling)。
struct BakedPictures {
    std::array<std::string, 4> path;
    std::array<TextureSampling, 4> sampling{};
};

// `pictures`: `mesh` のマテリアルごとに 1 つ (足りない分: なし)。
std::string WriteBakedMesh(const MeshData& mesh, const std::vector<BakedPictures>& pictures);

// メッシュと、そのマテリアルの絵を、`file` がパスである画像として渡したもの (パスごとに画像 1 つ)。
// `samplingOfImage` (省略可) には、画像ごとの読み方が入る。焼いたメッシュでない、新しい形式、
// または壊れているときは nullopt と *error (日本語)。
std::optional<MeshData> ReadBakedMesh(std::string_view bytes, std::string* error, std::vector<TextureSampling>* samplingOfImage = nullptr);

// クリップ 1 つを .rmclip に (書き出し)。
std::string WriteBakedClip(const Clip& clip);
// .rmclip を読む。クリップのファイルでない・新しい形式・壊れている・クリップが 1 つでない: nullopt と *error。
std::optional<Clip> ReadBakedClip(std::string_view bytes, std::string* error);
// `mesh.clipFiles` のクリップを `read` (ゲームの中のパス -> バイト列) で読んで、並びの順に `mesh.clips` に足す。読めない
// ファイルは飛ばして、その理由を返す (空: 全部読めた)。読み終えたら clipFiles は空。
std::vector<std::string> LoadClipFiles(MeshData& mesh, const std::function<std::optional<std::string>(std::string_view path)>& read);

// エディターの LOD のキャッシュ: `mesh` の段 (lods・lodCull) を鍵 `key` と一緒に書く。
std::string WriteLodCache(const MeshData& mesh, uint64_t key);
// キャッシュを読んで `mesh` の lods・lodCull にする。鍵が違う・壊れている・段がその形に合わない: false (mesh はそのまま)。
bool ReadLodCache(std::string_view bytes, uint64_t key, MeshData& mesh);

}  // namespace rm::space3d

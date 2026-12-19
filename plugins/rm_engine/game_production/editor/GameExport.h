#pragma once
// ゲームの書き出し (ゲームソフトの書き出しパネルと、チェックのコマンドライン): 書き出し先のフォルダに
// 入るもの - ゲームのデータとシーン、それが使うアセットだけ、それが使うプラグイン -
// 核のエクスポーター (editor/export/Exporter.h) に渡し、それが exe をリンクする。
//
//   .rmpf  ゲームのデータ  "export": { "exeName": "…" }            (ExportSettings: プロジェクトのデータ、Undo できる)
//   UserSettings/Layout.json  ゲームのビュー  "export": { "output": "…" }   (出力先: この PC のもの、プロジェクトのデータではない)

#include "base/Json.h"
#include "base/Ref.h"
#include "core/PluginId.h"
#include "core/reflect/Reflect.h"
#include "editor/export/Exporter.h"
#include "editor/plugin/Software.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/editor/ScriptBuild.h"
#include "rm_engine/game_production/runtime/SceneFile.h"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace rm::game_production {

// 起動のロゴ (設計 NEXT_DESIGN 16 章。ゲームに入る形は game/SplashPlan.h): 作った人のロゴ 1 枚。
RM_STRUCT(Label="チームのロゴ")
struct SplashLogoSetting {
    RM_PROPERTY(Edit, Label="画像", Tooltip="エンジンのロゴの後に出す絵 (チームの名前など)。絵の色のまま、背景の真ん中に出します。透明な所は背景の色", AssetKind="image") AssetRef image;
    RM_PROPERTY(Edit, Label="出す時間 (秒)", Tooltip="浮かび上がる・消えるフェードを含む長さ", Min=0.5, Max=10, Step=0.1, Decimals=1) float seconds = 2;
};

// 書き出したゲームの起動のロゴ (UE 風: 背景の真ん中にロゴだけが、ゆっくり浮かび上がって消える)。エディターの Play では出さない。
RM_STRUCT(Label="起動のロゴ")
struct SplashSettings {
    RM_PROPERTY(Edit, Label="エンジンのロゴを出す", Tooltip="書き出したゲームを開いたとき、最初に RM Engine のロゴを出します。その間にゲームを読むので、窓はすぐに出ます。オフでも、下のチームのロゴは出せます") bool engineLogo = true;
    RM_PROPERTY(Edit, Label="出す時間 (秒)", Tooltip="エンジンのロゴを出す長さ (フェードを含む)。ゲームを読むのがもっと長ければ、読み終わるまで出します", Min=0.5, Max=10, Step=0.1, Decimals=1) float seconds = 2;
    RM_PROPERTY(Edit, Label="フェード (秒)", Tooltip="ロゴが浮かび上がる・消える長さ (どのロゴも同じ)", Min=0, Max=3, Step=0.1, Decimals=1) float fade = 0.6f;
    RM_PROPERTY(Edit, Label="飛ばせる", Tooltip="キー・クリック・ゲームパッドのボタンで、今のロゴを飛ばせます (出てから 0.5 秒後から。ゲームを読み終わるまでは最後のロゴを出したまま)") bool skippable = true;
    RM_PROPERTY(Edit, Label="背景の色", Tooltip="ロゴの後ろの色。エンジンのロゴは、この色の上で目立つ白か黒で出ます", Rgb) Color background{0, 0, 0, 1};
    RM_PROPERTY(Edit, Label="チームのロゴ", Tooltip="エンジンのロゴの後に、上から順に 1 枚ずつ出す絵") std::vector<SplashLogoSetting> logos;
};

RM_STRUCT()
struct ExportSettings {
    RM_PROPERTY() std::string exeName;  // 空: ゲームの名前から作る (欄に表示される)
    // デバッグコンソール (プラグイン rm_engine/debug_console) をゲームに入れる。オフ (既定) ならコードごと入らない
    // (遊ぶ人がコマンドを打てない)。入れるのは、そのプラグインのエディターの部分が出す ExportInclude。
    RM_PROPERTY() bool debugConsole = false;
    RM_PROPERTY(Edit, Label="起動のロゴ") SplashSettings splash;
};

// 書き出しパネルが見せて編集するもの: ゲームの名前 (= ゲームの設定の ゲームの名前)、exe の名前、
// 出力先、デバッグ用。描くたびにデータから埋める。編集は値のある所へ行く。
RM_STRUCT(Label="書き出し")
struct ExportView {
    RM_PROPERTY(Edit, Label="ゲームの名前", Tooltip="ウィンドウのタイトルと exe の説明に使います (ゲームの設定の「ゲームの名前」と同じもの)") std::string title;
    RM_PROPERTY(Edit, Label="exe の名前", Tooltip="書き出す exe のファイルの名前 (.exe は付けない)。空にするとゲームの名前から作ります") std::string exeName;
    RM_PROPERTY(Edit, Label="出力先", Tooltip="書き出すフォルダ。この PC の設定で、プロジェクトのデータには入りません") std::string output;
    RM_PROPERTY(Edit, Label="デバッグ用", Tooltip="スクリプトを最適化なしで作り、Scripts.pdb を付けます (Visual Studio でブレークポイントを置ける。<ゲーム>.exe --wait-debugger でつなぐのを待てます)。PDB にはこの PC のパスが入るので、配るときは切ります") bool debug = false;
    RM_PROPERTY(Edit, Label="デバッグコンソールを入れる", Tooltip="書き出したゲームでも、ゲームの設定の「デバッグコンソール」のキーでコマンドとログの欄を開けるようにします (テストを頼む人に渡すとき)。オフならコードごと入らないので、遊ぶ人はコマンドを打てません。配るときは切ります") bool debugConsole = false;
};

// 1 回の書き出しの材料 (開いているプロジェクトの今の状態 - 保存されたものだけではない)。
struct GameExportInput {
    std::string title;
    std::string exeName;
    std::filesystem::path outDir;
    json::Value settings;  // 保存されたままの GameSettings (知らないキーも)
    // シーン: プロジェクトのフォルダからのパス ("Assets/Scenes/Main.rmscene") とファイルの中身を、
    // 一覧の順に (ScenesForExport)。ゲームは `first` から始まる。
    std::vector<std::pair<std::string, std::string>> scenes;
    // シーンの外のファイル (SceneData/…: runtime/SceneData.h) のパスと中身。同じパスで入れる。
    std::vector<std::pair<std::string, std::string>> sceneData;
    // 名指されていなくても入れるアセット (データのアセット .rmdata 全部: rm::Data::All が読む)。
    std::vector<std::string> alwaysAssets;
    size_t first = 0;
    AssetRef icon;
    std::vector<PluginId> plugins;          // ExportPlugins の順
    std::filesystem::path projectRoot;
    std::function<std::filesystem::path(const AssetRef&)> assetFile;  // 今のアセットのファイル (空: ない)
    // ゲームのスクリプト。書き出しのワーカーでそのためにビルドする (Release、デバッグ情報なし:
    // ScriptBuildRequest::forExport)。ソースがなければ Scripts.dll も作らない。ビルドが失敗したら
    // 書き出しは止まる。
    ScriptBuildRequest scripts;
    std::filesystem::path iconFile;         // アイコンのファイル (空: なし) - UI スレッドで見つける
    // 起動のロゴの設定と、そのチームのロゴのファイル (splash.logos と同じ順。空: 見つからない) - UI スレッドで見つける。
    SplashSettings splash;
    std::vector<std::filesystem::path> splashFiles;
};

// ゲームに入るシーン (GameScenes: 一覧のもの、一覧になければ開いているもの) とそのファイルの
// 中身: 開いているものは今の状態 (`openPath`, `openText`)、ほかは `read` が返すもの
// (パス, 中身。nullopt: 外す、その id は `unread` に入る)。`first`: 一覧の最初のシーンの位置
// (FirstScene) をそれらの中で - 開いているものが外れるときはその位置。
struct ExportScenes {
    std::vector<std::pair<std::string, std::string>> scenes;
    size_t first = 0;
    std::vector<std::string> unread;
};
ExportScenes ScenesForExport(const SceneList& list, const AssetRef& open, const std::string& openPath, const std::string& openText,
                             const std::function<std::optional<std::pair<std::string, std::string>>(const AssetRef&)>& read);

// `v` に書かれたアセットの id (シーン、Prefab): アセットの id である文字列すべて、それぞれ 1 回。
std::vector<std::string> AssetIdsIn(const json::Value& v);

// --- ベイク (設計 RME_PLATFORM 5-a: ゲーム用の形に変える) ---------------------------------------
// ゲームが使うアセットで、プロジェクトの中で見つけたもの (UI スレッドで: id はエディターのもの)。
struct ExportAsset {
    std::string id;
    std::filesystem::path file;
    std::string rel;  // プロジェクトのフォルダから ("Assets/Models/house.gltf")
    std::filesystem::path projectRoot;
    // このゲームに入るアセット全部の id -> ファイル (CollectAssets が作る。ほかのアセットを名指すアセット -
    // マテリアルの絵 - を焼くときに引く。ワーカーのスレッドでも読める写し)。
    std::shared_ptr<const std::map<std::string, std::filesystem::path>> files;
    // このゲームに入る文書の中身: シーン・エンジンの JSON のアセット (.rm… : Prefab・状態とルール …)・スクリプトのソース
    // (Assets/Scripts の .h / .cpp)。ほかのアセットの中の物を名前で指していないかを見るのに (3D モデル: 使っているクリップだけ焼く)。
    std::shared_ptr<const std::vector<std::string>> documents;
};
enum class BakeResult { NotMine, Done, Failed };
struct ExportBaked {
    std::vector<pak::Entry> files;  // .rmpak に入れる (ゲーム自身のパス: "Baked/…")
    std::string path;               // ゲームがそのアセットを読むときのパス (game.json "assets": id -> パス)
    std::string note;               // 書き出しのログの 1 行
};
// RuntimeRegistry の口: 項目は ExportBaker (static)。ある種類のアセットを知っているプラグインの
// エディター側が出す (ゲーム制作 × 3D: 3D モデルとその絵、画像は DDS)。アセットごとに順に尋ね、
// NotMine と言わない最初のものが焼く。誰も焼かないアセットはファイルのまま入る。書き出しの
// ワーカースレッドで動く (ファイルを読むだけ)。
inline constexpr char kExportBakePoint[] = "rm_engine.game_production.export_bake";
struct ExportBaker {
    BakeResult (*bake)(const ExportAsset& asset, ExportBaked& out, std::string* error) = nullptr;
    // ゲームがこのベイカーのプラグインを必要とするアセットなら true (音: 音声 - どのシーンにもその
    // 部品がなくても (スクリプトの欄)、ゲームはそのプラグインで鳴らす)。そのプラグインがゲームに入る。
    // null: 決して (ゲームがどのみち持つプラグイン: 空間のもの)。UI スレッドで。
    bool (*needsPlugin)(const ExportAsset& asset) = nullptr;
};

// 書き出しの設定でゲームに入れるプラグイン (デバッグコンソール): そのプラグインのエディターの部分が出す。`wanted` が true を
// 返せば、出したプラグイン (と前提) がゲームに入る。UI スレッドで。
inline constexpr char kExportIncludePoint[] = "rm_engine.game_production.export_include";
struct ExportInclude {
    bool (*wanted)(const ExportSettings& settings) = nullptr;
};

// 書き出す前の確かめ (UI スレッド。書き出しは止めない: 足した行を警告としてログに出す)。ゲームに入るシーンごとに、
// エディターのシーン (部品の型が分かる形) で呼ぶ。
inline constexpr char kExportCheckPoint[] = "rm_engine.game_production.export_check";
struct ExportCheck {
    void (*check)(editor::SoftwareHost& host, const Scene& scene, std::vector<std::string>& warnings) = nullptr;
};

// シーンが使うすべてのアセット (置く Prefab、たどったもの、そのアセットも)を、今のファイルと
// ともに - UI スレッドで。アセットでない id (エンティティの名前でそう見えるもの、なくなった
// ファイル) とプロジェクトの外のファイルは外す。
std::vector<ExportAsset> CollectAssets(const GameExportInput& in);

// 起動のロゴの並びの始め: 背景・フェード・飛ばせるか、エンジンのロゴ (出すとき)。チームのロゴは MakeRequest が足す。
game::SplashPlan SplashPlanOf(const SplashSettings& settings);
// チームのロゴの .rmpak の中のパス (index は 0 から。拡張子は小文字に: "rm/splash/1.png")。
std::string SplashLogoPath(size_t index, std::string extension);

// エクスポーターの依頼: game.json、シーン、アセット (それぞれを受け取る最初のベイカーが焼く。
// なければファイルのまま)、アイコン (`iconFile`、そのまま読む)。ワーカースレッドで。何かが
// 読めない・焼けない、またはこの PC のパスがゲームに書かれてしまうときは false と *error (日本語)。
// `note` には焼いたアセットごとに 1 行入る。
bool MakeRequest(const GameExportInput& in, const std::vector<ExportAsset>& assets, const std::vector<const ExportBaker*>& bakers,
                 editor::exporter::Request& out, const std::function<void(const std::string&)>& note, std::string* error);

}  // namespace rm::game_production

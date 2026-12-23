#include "rm_engine/game_production/editor/GameExport.h"

#include "base/Utf.h"
#include "core/asset/AssetIndex.h"
#include "editor/export/ExportPlan.h"
#include "editor/lang/Lang.h"
#include "rm_engine/game_production/runtime/GamePlayer.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <unordered_map>

namespace fs = std::filesystem;

namespace rm::game_production {

namespace {

std::optional<std::string> ReadAll(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    return std::string{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}  // namespace

ExportScenes ScenesForExport(const SceneList& list, const AssetRef& open, const std::string& openPath, const std::string& openText,
                             const std::function<std::optional<std::pair<std::string, std::string>>(const AssetRef&)>& read) {
    ExportScenes out;
    const AssetRef first = FirstScene(list);
    std::optional<size_t> firstAt, openAt;
    for (const AssetRef& ref : GameScenes(list, open)) {
        if (!ref.Empty() && !SceneBuilt(list, ref)) continue;  // (ビルドから外す: ゲームの設定 ▸ ビルド)
        if (ref == open) {
            openAt = out.scenes.size();
            if (!first.Empty() && ref == first) firstAt = openAt;
            out.scenes.push_back({openPath, openText});
            continue;
        }
        auto file = read(ref);
        if (!file) {
            out.unread.push_back(ref.guid);
            continue;
        }
        if (ref == first) firstAt = out.scenes.size();
        out.scenes.push_back(std::move(*file));
    }
    out.first = firstAt ? *firstAt : openAt.value_or(0);
    return out;
}

std::vector<std::string> AssetIdsIn(const json::Value& v) {
    std::vector<std::string> out;
    auto visit = [&](auto&& self, const json::Value& x) -> void {
        if (x.IsString()) {
            if (asset::IsGuid(x.AsString()) && std::find(out.begin(), out.end(), x.AsString()) == out.end()) out.push_back(x.AsString());
        } else if (x.IsArray()) {
            for (const auto& i : x.Items()) self(self, i);
        } else if (x.IsObject()) {
            for (const auto& [k, i] : x.Members()) self(self, i);
        }
    };
    visit(visit, v);
    return out;
}

std::vector<ExportAsset> CollectAssets(const GameExportInput& in) {
    std::vector<std::string> ids;
    auto add = [&](const json::Value& doc) {
        for (const std::string& id : AssetIdsIn(doc)) {
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
        }
    };
    auto documents = std::make_shared<std::vector<std::string>>();
    for (const auto& s : in.scenes) {
        if (auto doc = json::Parse(s.second)) add(*doc);
        documents->push_back(s.second);
    }
    // ゲームの設定が名指すもの: シーンの切り替えの演出の既定 (絵で切るの絵)。
    add(in.settings.Get("transition"));
    // 音のミキサー (.rmmixer: ゲームはファイルのまま読む。docs/AUDIO_MIXER.md)。
    add(in.settings.Get("mixer"));
    // ゲームの文字の表 (.rmtext: ゲームはファイルのまま読む。docs/LANGUAGE_DIALOG.md)。
    add(in.settings.Get("language"));
    // 実績の一覧 (.rmachievements: ゲームはファイルのまま読む。中の絵もたどる。docs/ACHIEVEMENTS.md)。
    add(in.settings.Get("achievements"));
    // 名指されていなくても入れるもの (データのアセット)。
    for (const std::string& id : in.alwaysAssets) {
        if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
    }
    std::vector<ExportAsset> out;
    for (size_t i = 0; i < ids.size(); ++i) {
        const fs::path file = in.assetFile(AssetRef{ids[i]});
        if (file.empty()) continue;  // ほかのものの id (エンティティのもの) か、なくなったファイル: ゲームはそれなしで描く
        const std::string rel = PathToUtf8(file.lexically_normal().lexically_relative(in.projectRoot.lexically_normal()).generic_wstring());
        if (!editor::exporter::PortablePath(rel)) continue;  // プロジェクトの外: ゲームには書かない
        if (std::any_of(out.begin(), out.end(), [&](const ExportAsset& a) { return a.rel == rel; })) continue;
        out.push_back({ids[i], file, rel, in.projectRoot});
        // Prefab はさらに置く (自分のアセット、中の Prefab)。エンジン自身の別の種類のファイル (.rm...,
        // JSON) もさらに名指すことがある (パーティクルの効果: その部品の .rmfx ファイル)。
        if (const std::wstring ext = file.extension().wstring(); ext.size() > 3 && ext.starts_with(L".rm")) {
            if (const auto bytes = ReadAll(file)) {
                if (auto doc = json::Parse(*bytes)) {
                    add(*doc);
                    documents->push_back(*bytes);
                }
            }
        }
    }
    // スクリプトのソース (名前でクリップを流す: anim.PlayClip("Run") など)。
    std::error_code ec;
    for (fs::recursive_directory_iterator it(ScriptsFolder(in.projectRoot), ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring e = it->path().extension().wstring();
        if (!it->is_regular_file(ec) || (e != L".h" && e != L".cpp" && e != L".hpp" && e != L".inl")) continue;
        if (const auto bytes = ReadAll(it->path())) documents->push_back(*bytes);
    }
    auto files = std::make_shared<std::map<std::string, fs::path>>();
    for (const ExportAsset& a : out) files->emplace(a.id, a.file);
    for (ExportAsset& a : out) {
        a.files = files;
        a.documents = documents;
    }
    return out;
}

game::SplashPlan SplashPlanOf(const SplashSettings& settings) {
    game::SplashPlan plan;
    plan.background = settings.background.Alpha(1);
    plan.fade = settings.fade;
    plan.skippable = settings.skippable;
    if (settings.engineLogo) plan.cards.push_back({game::kEngineLogoPath, settings.seconds, true});
    return plan;
}

std::string SplashLogoPath(size_t index, std::string extension) {
    std::transform(extension.begin(), extension.end(), extension.begin(), [](char ch) { return static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); });
    return std::format("rm/splash/{}{}", index + 1, extension);
}

bool MakeRequest(const GameExportInput& in, const std::vector<ExportAsset>& assets, const std::vector<const ExportBaker*>& bakers,
                 editor::exporter::Request& out, const std::function<void(const std::string&)>& note, std::string* error) {
    auto fail = [&](std::string msg) {
        if (error) *error = std::move(msg);
        return false;
    };
    out = {};
    out.outDir = in.outDir;
    out.exeName = in.exeName;
    out.titleUtf8 = in.title;
    out.plugins = in.plugins;
    // スクリプト: 今のソースからその場でビルドする (古い DLL は決して使わない)。
    if (ScriptSourcesTime(in.scripts.project) != 0) {
        if (note) note(editor::TrU8("スクリプトをビルドしています (書き出し用。エンジンと同じ Release か Debug)"));
        ScriptBuildRequest r = in.scripts;
        r.forExport = true;
        const ScriptBuildResult built = BuildScripts(r);
        if (!built.ok) {
            std::string why = built.summary;
            for (const std::string& e : built.errors) why += "\n" + e;
            return fail(editor::TrU8F("スクリプトをビルドできないので書き出しません:\n{}", why));
        }
        out.scriptsDll = built.dll;
        out.scriptsPdb = built.pdb;  // (デバッグ用の時だけ)
    }
    out.privatePaths = {PathToUtf8(in.projectRoot)};
    if (!in.iconFile.empty()) {
        if (auto bytes = ReadAll(in.iconFile)) out.iconPng = std::move(*bytes);
    }
    // 起動のロゴ: エンジンのロゴ (エクスポーターが入れる) と、チームのロゴ (元の画像のまま: ゲームは WIC で読む。
    // 画像のベイカーの DDS は使わない)。
    {
        game::SplashPlan plan = SplashPlanOf(in.splash);
        for (size_t i = 0; i < in.splash.logos.size(); ++i) {
            const SplashLogoSetting& logo = in.splash.logos[i];
            if (logo.image.Empty()) continue;
            const std::filesystem::path file = i < in.splashFiles.size() ? in.splashFiles[i] : std::filesystem::path();
            const auto bytes = file.empty() ? std::nullopt : ReadAll(file);
            if (!bytes) {
                if (note) note(editor::TrU8F("★ 起動のロゴ: {} 枚目のチームのロゴの画像が見つからないので入れません", i + 1));
                continue;
            }
            const std::string path = SplashLogoPath(i, PathToUtf8(file.extension()));
            out.files.push_back({path, *bytes});
            plan.cards.push_back({path, logo.seconds, false});
        }
        if (!plan.cards.empty()) out.splash = std::move(plan);
    }
    // シーン、今の状態のまま。
    for (const auto& [path, text] : in.scenes) {
        if (!editor::exporter::PortablePath(path)) return fail(editor::TrU8F("シーンのファイルがプロジェクトの外にあります: {}", path));
        out.files.push_back({path, text});
    }
    auto has = [&](const std::string& path) {
        return std::any_of(out.files.begin(), out.files.end(), [&](const pak::Entry& e) { return e.path == path; });
    };
    for (const auto& [path, bytes] : in.sceneData) {
        if (!editor::exporter::PortablePath(path)) return fail(editor::TrU8F("シーンのファイルがプロジェクトの外にあります: {}", path));
        if (!has(path)) out.files.push_back({path, bytes});
    }
    // アセット: それぞれを受け取る最初のベイカーがゲーム自身の形に焼く。なければファイルのまま。
    json::Value map = json::Value::MakeObject();
    for (const ExportAsset& a : assets) {
        if (std::any_of(in.scenes.begin(), in.scenes.end(), [&](const auto& s) { return s.first == a.rel; })) {
            map.Set(a.id, a.rel);  // シーン: もう入っている (今の状態で)
            continue;
        }
        bool baked = false;
        for (const ExportBaker* b : bakers) {
            ExportBaked made;
            std::string why;
            const BakeResult r = b->bake(a, made, &why);
            if (r == BakeResult::NotMine) continue;
            if (r == BakeResult::Failed) return fail(editor::TrU8F("「{}」を焼けませんでした: {}", a.rel, why));
            for (pak::Entry& e : made.files) {
                if (!has(e.path)) out.files.push_back(std::move(e));
            }
            map.Set(a.id, made.path);
            if (!made.note.empty() && note) note(made.note);
            baked = true;
            break;
        }
        if (baked) continue;
        const auto bytes = ReadAll(a.file);
        if (!bytes) return fail(editor::TrU8F("アセットを読めません: {}", a.rel));
        map.Set(a.id, a.rel);
        if (!has(a.rel)) out.files.push_back({a.rel, *bytes});
    }

    // game.json: ゲームが最初に読むもの (GamePlayer.h)。
    json::Value game = json::Value::MakeObject();
    game.Set("kind", kGameDataKind);
    game.Set("format", kGameDataFormat);
    game.Set("title", in.title);
    game.Set("settings", in.settings);
    json::Value scenes = json::Value::MakeArray();
    for (const auto& s : in.scenes) scenes.Push(s.first);
    game.Set("scenes", std::move(scenes));
    game.Set("first", static_cast<int64_t>(in.first));
    game.Set("assets", std::move(map));
    // ゲームが読むものに、この PC のパスは決して入れない。
    if (const auto abs = editor::exporter::AbsolutePathsIn(game); !abs.empty()) {
        return fail(editor::TrU8F("ゲームのデータにこの PC のパスが入っています: {}\n相対パスにしてから書き出してください。", abs.front()));
    }
    out.files.insert(out.files.begin(), {kGameDataPath, json::Write(game)});
    return true;
}

}  // namespace rm::game_production

#include "editor/plugin/Plugins.h"

#include <fstream>

#include "editor/app/Integrity.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "base/Version.h"
#include "editor/lang/Lang.h"
#include "editor/plugin/PluginIndex.h"
#include "platform/Shell.h"

#include <algorithm>
#include <format>

namespace fs = std::filesystem;

namespace rm::editor {

void PluginRegistry::AddSoftware(SoftwareType type) {
    type.plugin = Current();
    if (const char* p = plugin_id_detail::PartProblem(type.id, 2, 64, "ソフトの ID が短すぎます", "ソフトの ID が長すぎます")) {
        log::Error("プラグイン {} のソフト「{}」を登録できません: {}", Current().Text(), type.id, p);
        return;
    }
    for (const auto& s : softwares_) {
        if (s.plugin == type.plugin && s.id == type.id) {
            log::Error("プラグイン {} がソフト「{}」を 2 回登録しました", Current().Text(), type.id);
            return;
        }
    }
    if (!type.create) {
        log::Error("プラグイン {} のソフト「{}」に作り方 (create) がありません", Current().Text(), type.id);
        return;
    }
    softwares_.push_back(std::move(type));
}

namespace {

struct ReadResult {
    bool found = false;
    std::optional<PluginManifest> manifest;
    std::string error;
};

ReadResult ReadManifest(const fs::path& folder) {
    ReadResult r;
    const fs::path file = folder / L"plugin.json";
    std::error_code ec;
    if (!fs::exists(file, ec)) return r;
    r.found = true;
    std::string err;
    if (auto bytes = platform::ReadFileBytes(file, &err)) {
        json::ParseError pe;
        if (auto doc = json::Parse(*bytes, &pe)) {
            r.manifest = ParsePluginManifest(*doc, &r.error);
        } else {
            r.error = TrU8F("plugin.json が壊れています ({} 行 {} 文字目: {})", pe.line, pe.column, pe.message);
        }
    } else {
        r.error = err;
    }
    return r;
}

fs::path FolderOf(const fs::path& root, const PluginId& id) { return root / PathFromUtf8(id.author) / PathFromUtf8(id.name); }

std::string FsError(const std::error_code& ec) { return platform::ErrorText(static_cast<DWORD>(ec.value())); }

fs::path WithSuffix(const fs::path& p, const wchar_t* suffix) {
    fs::path out = p;
    out += suffix;
    return out;
}

// よけておいた (<folder>.old) まま戻されなかった写し - CopyIn の 2 回の名前変更の間に
// アプリが止まった: 古い写しを元に戻すので、プラグインが失われることはない。
void PutBackInterrupted(const fs::path& to) {
    const fs::path aside = WithSuffix(to, L".old");
    std::error_code ec;
    if (fs::is_directory(to, ec) || !fs::is_directory(aside, ec)) return;
    fs::rename(aside, to, ec);
    if (ec) {
        log::Error("途中で止まったインストールの前の写しを戻せませんでした: {} ({})", PathToUtf8(aside), FsError(ec));
    } else {
        log::Warn("途中で止まったインストールがあったので、前の写しに戻しました: {}", PathToUtf8(to));
    }
}

// アンインストールで消せなかったもの (<folder>.removing): もう一度消してみる。
void RemoveLeftovers(const fs::path& folder) {
    const fs::path aside = WithSuffix(folder, L".removing");
    std::error_code ec;
    if (fs::exists(aside, ec)) fs::remove_all(aside, ec);
}

}  // namespace

void Plugins::Load(const fs::path& availableDir, const fs::path& installedDir, const fs::path& legacyDir) {
    availableDir_ = availableDir;
    installedDir_ = installedDir;
    std::error_code ec;
    // (全部は入れられなかった最初の起動は、次回もう一度最初の起動になる - 2026-11-19: 前は
    // フォルダーがあるだけで、残りが入らなかった)
    const fs::path unfinished = installedDir_ / L".first-start-unfinished";
    const bool firstStart = !fs::exists(installedDir_, ec) || fs::exists(unfinished, ec);
    Reload();  // 何かを入れる前に、エンジンの写しが分かっている (名前がログに出る)
    if (firstStart) {
        // このユーザーにとってのこのエンジンの最初の起動: 全エンジンで共有していたフォルダーに
        // 入っていたもの (ユーザーの選択を引き継ぐ)、無ければ付いてくる全部。
        fs::create_directories(installedDir_, ec);
        { std::ofstream mark(unfinished); }
        std::vector<PluginId> available, legacy;
        for (const BuiltinPlugin& b : BuiltinPlugins()) {
            if (fs::exists(FolderOf(availableDir_, b.id.Id()) / L"plugin.json", ec)) available.push_back(b.id.Id());
            if (!legacyDir.empty() && fs::exists(FolderOf(legacyDir, b.id.Id()) / L"plugin.json", ec)) legacy.push_back(b.id.Id());
        }
        const std::vector<PluginId> first = FirstStartInstalls(available, legacy);
        // 1 つずつ別に行う: 写せないもの (別のプログラムが持っているフォルダー) があっても、残りは止まらない。
        bool all = true;
        for (const PluginId& id : first) {
            std::string err;
            if (!CopyIn(id, &err)) {
                log::Error("{}", err);
                all = false;
            }
        }
        if (all) fs::remove(unfinished, ec);
        if (legacy.empty()) {
            log::Info("このエンジンの最初の起動なので、エンジンに入っているプラグインをすべてインストールしました ({} 個)", first.size());
        } else {
            log::Info("このエンジンの最初の起動なので、前に入れていたプラグイン ({}) と同じものをインストールしました ({} 個)", PathToUtf8(legacyDir), first.size());
        }
        Reload();
    }
    // 前から入っているプラグイン用に、このエンジンが持ってきたコネクター (新しいエンジンのもの):
    // プラグインを入れたときに来たはずのものと同じように、今来る。
    if (const std::vector<PluginId> bring = ConnectorsToBring(installed_, available_); !bring.empty()) {
        std::string err;
        if (!Install(bring, &err)) log::Error("{}", err);
        Reload();
    }
}

void Plugins::Reload() {
    const auto builtin = BuiltinPlugins();
    available_.clear();
    installed_.clear();
    needsNewerEngine_.clear();
    entries_.clear();
    registry_ = PluginRegistry{};

    std::vector<PluginCandidate> candidates;
    std::vector<bool> availableFlags;
    for (const BuiltinPlugin& b : builtin) {
        PluginCandidate cand;
        cand.id = b.id.Id();
        PutBackInterrupted(FolderOf(installedDir_, cand.id));
        RemoveLeftovers(FolderOf(installedDir_, cand.id));
        const ReadResult engineCopy = ReadManifest(FolderOf(availableDir_, cand.id));
        if (engineCopy.manifest) available_.push_back(*engineCopy.manifest);
        availableFlags.push_back(engineCopy.manifest.has_value());

        std::error_code ec;
        cand.installed = fs::is_directory(FolderOf(installedDir_, cand.id), ec);
        if (cand.installed) {
            const ReadResult mine = ReadManifest(FolderOf(installedDir_, cand.id));
            cand.manifestFound = mine.found;
            cand.manifest = mine.manifest;
            cand.manifestError = mine.error;
            if (mine.manifest) installed_.push_back(*mine.manifest);
        } else {
            cand.manifest = engineCopy.manifest;  // 表示名のため
        }
        candidates.push_back(std::move(cand));
    }

    // exe に無い、入っているプラグイン (ダウンロードした、コードの無い物)。コードのある物はまだ使えない。
    std::vector<PluginId> builtinIds;
    for (const BuiltinPlugin& b : builtin) builtinIds.push_back(b.id.Id());
    std::error_code dirEc;
    std::vector<PluginId> extras;
    for (fs::directory_iterator a(installedDir_, dirEc), end; !dirEc && a != end; a.increment(dirEc)) {
        std::error_code ec;
        if (!a->is_directory(ec)) continue;
        const std::string author = PathToUtf8(a->path().filename());
        for (fs::directory_iterator n(a->path(), ec), end2; !ec && n != end2; n.increment(ec)) {
            std::error_code e2;
            if (!n->is_directory(e2)) continue;
            std::string name = PathToUtf8(n->path().filename());
            for (const char* suffix : {".old", ".removing", ".installing"}) {
                const std::string s = suffix;
                if (name.size() > s.size() && name.compare(name.size() - s.size(), s.size(), s) == 0) name.resize(name.size() - s.size());
            }
            const PluginId id{author, name};
            if (PluginIdProblem(id.author, id.name)) continue;
            if (std::find(builtinIds.begin(), builtinIds.end(), id) != builtinIds.end()) continue;
            if (std::find(extras.begin(), extras.end(), id) == extras.end()) extras.push_back(id);
        }
    }
    std::sort(extras.begin(), extras.end(), [](const PluginId& x, const PluginId& y) { return x.Text() < y.Text(); });
    std::vector<InstalledCopy> copies;
    for (const PluginId& id : extras) {
        PutBackInterrupted(FolderOf(installedDir_, id));
        RemoveLeftovers(FolderOf(installedDir_, id));
        std::error_code ec;
        if (fs::is_directory(FolderOf(installedDir_, id), ec)) {
            copies.push_back({id, fs::exists(FolderOf(installedDir_, id) / L"download.json", ec)});
        }
    }
    // 前のエンジンが写したのに、このエンジンにはもう無いもの: 消す (Hub に「使用中」のまま残らない)。
    for (const PluginId& id : RetiredCopies(copies, builtinIds)) {
        const fs::path folder = FolderOf(installedDir_, id);
        const fs::path aside = WithSuffix(folder, L".removing");
        std::error_code ec;
        fs::remove_all(aside, ec);
        fs::rename(folder, aside, ec);
        if (ec) {
            log::Warn("このエンジンにはもう無いプラグインの古い写しを消せませんでした: {} ({})", PathToUtf8(folder), FsError(ec));
            continue;
        }
        fs::remove_all(aside, ec);  // (消し残りは次の起動で RemoveLeftovers が消す)
        log::Info("このエンジンにはもう無いプラグインの古い写しを消しました: {}", id.Text());
    }
    for (const PluginId& id : extras) {
        std::error_code ec;
        if (!fs::is_directory(FolderOf(installedDir_, id), ec)) continue;
        PluginCandidate cand;
        cand.id = id;
        cand.installed = true;
        const ReadResult mine = ReadManifest(FolderOf(installedDir_, id));
        cand.manifestFound = mine.found;
        cand.manifest = mine.manifest;
        cand.manifestError = mine.error;
        if (cand.manifest && cand.manifest->code) {
            cand.manifest.reset();
            cand.manifestError = TrU8("コードのあるプラグインは、まだダウンロードして使えません");
        }
        if (cand.manifest) installed_.push_back(*cand.manifest);
        candidates.push_back(std::move(cand));
        availableFlags.push_back(false);
    }
    // 動く一番古いエンジンの版より古いエンジン: 使わない (入っている写しの plugin.json の engine.min)。
    for (PluginCandidate& cand : candidates) {
        if (!cand.installed || !cand.manifest || cand.manifest->engineMin.empty()) continue;
        if (const auto c = CompareVersions(kEngineVersion, cand.manifest->engineMin); c && *c < 0) {
            cand.manifestError = TrU8F("エンジン {} 以降が要ります (今は {})", cand.manifest->engineMin, kEngineVersion);
            needsNewerEngine_.push_back(cand.id);
            cand.manifest.reset();
        }
    }

    PluginResolution res = ResolvePlugins(candidates);
    for (size_t i = 0; i < candidates.size(); ++i) {
        PluginStatus st = res.statuses[i];
        if (!candidates[i].manifest) {
            for (const auto& m : available_) {
                if (m.id == st.id) st.displayName = m.displayName;  // 入っている plugin.json が読めない
            }
        }
        Entry entry{std::move(st), availableFlags[i], candidates[i].installed};
        const PluginManifest* m = candidates[i].manifest ? &*candidates[i].manifest : nullptr;
        for (const auto& a : available_) {
            if (!m && a.id == entry.status.id) m = &a;
        }
        std::error_code mec;
        entry.downloaded = entry.installed && fs::exists(FolderOf(installedDir_, entry.status.id) / L"download.json", mec);
        if (m) entry.version = m->version;
        if (m && m->connectorFor) {
            entry.connector = true;
            entry.joins = m->requirements;
        }
        entries_.push_back(std::move(entry));
    }
    for (const size_t i : res.order) {
        if (i >= builtin.size()) continue;  // (exe に無い、コードの無いプラグイン: 登録するものは無い)
        // 先にランタイムの部分 (書き出したゲームも登録するもの)、次にエディターの部分。
        const PluginId id = entries_[i].status.id;
        RegisterRuntimeParts(registry_, std::span<const PluginId>(&id, 1));
        if (!builtin[i].registerEditor) continue;  // エディター側のものは無い (例: 2D 空間)
        registry_.BeginPlugin(id);
        builtin[i].registerEditor(registry_);
        registry_.EndPlugin();
    }
    LoadTemplates();
    for (const auto& e : entries_) {
        const PluginStatus& s = e.status;
        if (s.state == PluginState::Enabled) {
            log::Info("プラグイン: {} ({})", s.displayName, s.id.Text());
        } else if (s.state != PluginState::NotInstalled) {
            log::Warn("プラグイン {} ({}) は使えません: {}", s.displayName, s.id.Text(), s.reason);
        }
    }
}

void Plugins::LoadTemplates() {
    std::vector<ProjectTemplate> list{BlankTemplate()};
    for (const Entry& entry : entries_) {
        const PluginId id = entry.status.id;
        // エンジンの写し。ただしダウンロードした新しい版が入っていればそれ、exe に無い物は入っている写し (有効なときだけ)。
        bool mine = false;
        for (const PluginManifest& m : installed_) {
            if (m.id == id) mine = !entry.available || NewerThanEngine(m, available_);
        }
        if (!entry.available && (!mine || entry.status.state != PluginState::Enabled)) continue;
        const fs::path root = mine ? installedDir_ : availableDir_;
        std::error_code ec;
        std::vector<fs::path> files;
        for (fs::directory_iterator it(FolderOf(root, id) / L"templates", ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            if (fs::is_regular_file(it->path() / L"template.json", e2)) files.push_back(it->path() / L"template.json");
        }
        std::sort(files.begin(), files.end());
        for (const fs::path& file : files) {
            std::string err;
            auto bytes = platform::ReadFileBytes(file, &err);
            json::ParseError pe;
            auto doc = bytes ? json::Parse(*bytes, &pe) : std::nullopt;
            if (bytes && !doc) err = TrU8F("JSON が壊れています ({} 行 {} 文字目: {})", pe.line, pe.column, pe.message);
            auto t = doc ? ParseTemplate(*doc, id, &err) : std::nullopt;
            if (!t) {
                log::Warn("テンプレートを読めませんでした: {} ({})", PathToUtf8(file), err);
                continue;
            }
            t->folder = file.parent_path();
            list.push_back(std::move(*t));
        }
    }
    templates_ = BuildTemplateTree(std::move(list));
    for (const auto& w : templates_.warnings) log::Warn("テンプレート: {}", w);
    softwareGroups_ = GroupPluginsBySoftware(templates_, available_);
}

// 「準備できている」入っている写し。エンジンが古くて動かない物は数えない (数えると、それを前提にする物を入れる計画が
// 「もうある」と飛ばし、入れても使えないままだった - 2026-12-04)。
std::vector<PluginId> Plugins::Ready() const {
    std::vector<PluginId> ready = ReadyPlugins(installed_, available_);
    std::erase_if(ready, [&](const PluginId& id) { return std::find(needsNewerEngine_.begin(), needsNewerEngine_.end(), id) != needsNewerEngine_.end(); });
    return ready;
}

std::vector<PluginId> Plugins::TemplateInstallPlan(size_t node, std::vector<PluginId>* unavailable) const {
    return editor::TemplateInstallPlan(TemplatePlugins(templates_, node), available_, Ready(), unavailable);
}

const Plugins::Entry* Plugins::Find(const PluginId& id) const {
    for (const auto& e : entries_) {
        if (e.status.id == id) return &e;
    }
    return nullptr;
}

bool Plugins::IsEnabled(const PluginId& id) const {
    const Entry* e = Find(id);
    return e && e->status.state == PluginState::Enabled;
}

std::filesystem::path Plugins::InstalledFolder(const PluginId& id) const {
    return installedDir_ / PathFromUtf8(id.author) / PathFromUtf8(id.name);
}

std::string Plugins::DisplayName(const PluginId& id) const {
    const Entry* e = Find(id);
    return e ? TrU8(e->status.displayName) : id.Text();
}

std::vector<PluginId> Plugins::InstallPlan(const PluginId& id, std::vector<PluginId>* unavailable) const {
    // 「準備できている」 = 入っていて、読めて、このエンジンの写しと同じ。壊れた写しや古い写しはもう一度写す。
    return editor::InstallPlan(id, available_, Ready(), unavailable);
}

std::vector<Dependent> Plugins::Dependents(const PluginId& id) const { return editor::Dependents(id, installed_); }

bool Plugins::CopyIn(const PluginId& id, std::string* error) { return CopyIn(id, FolderOf(availableDir_, id), error); }

bool Plugins::CopyIn(const PluginId& id, const fs::path& from, std::string* error) {
    const fs::path to = FolderOf(installedDir_, id);
    const fs::path temp = WithSuffix(to, L".installing");
    const fs::path aside = WithSuffix(to, L".old");
    auto fail = [&](const wchar_t* step, const std::error_code& why) {
        std::error_code ignored;
        fs::remove_all(temp, ignored);
        if (error) *error = TrU8F("「{}」をインストールできませんでした ({}): {}", DisplayName(id), WideToUtf8(Tr(step)), FsError(why));
        return false;
    };
    // 古い写しは、新しい写しが置かれるまで消さない:
    //   1. エンジンのファイルをその隣に写す (<folder>.installing)    失敗 -> 古い写しはそのまま
    //   2. 古い写しをよける (<folder>.old)                               失敗 -> 古い写しはそのまま
    //   3. 新しい写しを所定の場所に置く                                  失敗 -> 古い写しを戻す
    //   4. 古い写しを消す                                                失敗 -> 残りかすだけ (次回消す)
    PutBackInterrupted(to);
    std::error_code ec;
    fs::remove_all(temp, ec);
    fs::remove_all(aside, ec);
    fs::create_directories(temp.parent_path(), ec);
    std::error_code copyEc;
    fs::copy(from, temp, fs::copy_options::recursive | fs::copy_options::overwrite_existing, copyEc);
    if (copyEc) return fail(TrKey(L"ファイルを写す"), copyEc);

    const bool hadOld = fs::is_directory(to, ec);
    if (hadOld) {
        std::error_code asideEc;
        fs::rename(to, aside, asideEc);
        if (asideEc) return fail(TrKey(L"前の写しをよける"), asideEc);  // 中のファイルが別のアプリで開かれている ...
    }
    std::error_code placeEc;
    fs::rename(temp, to, placeEc);
    if (placeEc) {
        if (hadOld) {
            std::error_code backEc;
            fs::rename(aside, to, backEc);
            if (backEc) log::Error("前の写しを戻せませんでした: {} ({})", PathToUtf8(aside), FsError(backEc));
        }
        return fail(TrKey(L"新しい写しを置く"), placeEc);
    }
    if (hadOld) {
        std::error_code removeEc;
        fs::remove_all(aside, removeEc);
        if (removeEc) log::Warn("前の写しを消せませんでした (次のインストールで消します): {} ({})", PathToUtf8(aside), FsError(removeEc));
    }
    log::Info("プラグインをインストールしました: {} ({})", DisplayName(id), id.Text());
    return true;
}

bool Plugins::Install(const std::vector<PluginId>& ids, std::string* error) {
    for (const PluginId& id : ids) {
        if (!CopyIn(id, error)) return false;
    }
    return true;
}

std::vector<PluginId> Plugins::InstalledAndAvailable() const {
    std::vector<PluginId> out;
    for (const Entry& e : entries_) {
        if (!e.installed || !e.available) continue;
        // ダウンロードした、エンジンの写しより新しい版: エンジンを更新しても古い写しで上書きしない。
        const bool newer = std::any_of(installed_.begin(), installed_.end(),
                                       [&](const PluginManifest& m) { return m.id == e.status.id && NewerThanEngine(m, available_); });
        if (!newer) out.push_back(e.status.id);
    }
    return out;
}

bool Plugins::InstallDownloaded(const PluginId& expected, const fs::path& folder, const json::Value& marker, std::string* error) {
    std::error_code ec;
    auto done = [&](bool ok) {
        fs::remove_all(folder, ec);
        return ok;
    };
    const ReadResult r = ReadManifest(folder);
    if (!r.manifest) {
        if (error) *error = TrU8F("落とした plugin.json を読めません: {}", r.error);
        return done(false);
    }
    if (r.manifest->id != expected) {
        if (error) *error = TrU8F("落とした plugin.json の ID ({}) が一覧 ({}) と違います", r.manifest->id.Text(), expected.Text());
        return done(false);
    }
    if (r.manifest->code) {
        if (error) *error = TrU8("コードのあるプラグインは、まだダウンロードして使えません");
        return done(false);
    }
    if (!r.manifest->engineMin.empty()) {
        if (const auto c = CompareVersions(kEngineVersion, r.manifest->engineMin); !c || *c < 0) {
            if (error) *error = TrU8F("エンジン {} 以降が要ります (今は {})", r.manifest->engineMin, kEngineVersion);
            return done(false);
        }
    }
    std::string err;
    if (!platform::WriteFileAtomic(folder / L"download.json", json::Write(marker, true), &err)) {
        if (error) *error = err;
        return done(false);
    }
    const bool ok = CopyIn(expected, folder, error);
    if (ok) log::Info("ダウンロードしたプラグインを置きました: {} ({}) 版 {}", r.manifest->displayName, expected.Text(), r.manifest->version);
    return done(ok);
}

Plugins::EngineRefreshPlan Plugins::PlanEngineRefresh(const fs::path& fileList, const fs::path& availableDir, const fs::path& installedDir,
                                                      const std::vector<PluginId>& candidates) {
    // どのスレッドからでも: ファイルを読むだけ (ログも翻訳もアプリのものも使わない)。
    EngineRefreshPlan plan;
    std::error_code ec;
    if (!fs::is_directory(installedDir, ec)) return plan;
    plan.listHash = platform::Sha256File(fileList);
    std::string kept;
    if (auto bytes = platform::ReadFileBytes(installedDir / L"engine_files.sha256", nullptr)) kept = *bytes;
    if (!integrity::EngineChanged(plan.listHash, kept)) return plan;
    plan.looked = true;

    std::optional<std::vector<integrity::FileEntry>> list;
    if (plan.listHash) {
        std::string err;
        auto bytes = platform::ReadFileBytes(fileList, &err);
        auto doc = bytes ? json::Parse(*bytes) : std::nullopt;
        if (doc) list = integrity::ParseFileList(*doc, nullptr);  // (UI スレッド以外では翻訳したメッセージを使わない)
        if (!list) plan.listError = err.empty() ? PathToUtf8(fileList) : err;
    }
    plan.refresh = integrity::PluginsToRefresh(
        list, candidates,
        [&](const PluginId& id, const std::string& rel) { return platform::Sha256File(FolderOf(installedDir, id) / PathFromUtf8(rel)); },
        [&](const PluginId& id) {
            const auto engine = platform::ReadFileBytes(FolderOf(availableDir, id) / L"plugin.json", nullptr);
            const auto mine = platform::ReadFileBytes(FolderOf(installedDir, id) / L"plugin.json", nullptr);
            return engine && (!mine || *mine != *engine);  // 読めないエンジンの写しは写さない
        });
    return plan;
}

std::vector<PluginId> Plugins::ApplyEngineRefresh(const EngineRefreshPlan& plan) {
    if (!plan.looked) return {};
    if (!plan.listError.empty()) log::Warn("ファイルの一覧を読めないので、入れたプラグインは plugin.json だけを比べました: {}", plan.listError);
    std::vector<PluginId> copied;
    bool allCopied = true;
    for (const PluginId& id : plan.refresh) {
        std::string err;
        if (CopyIn(id, &err)) {
            copied.push_back(id);
        } else {
            allCopied = false;
            log::Error("{}", err);
        }
    }
    if (!copied.empty()) {
        log::Info("エンジンが新しくなったので、入れたプラグインを写し直しました ({} 個)", copied.size());
        Reload();
    }
    // 何か失敗した (または印を付けるリストが無い) ときは、次の起動でもう一度調べる。
    if (plan.listHash && allCopied) {
        std::string err;
        if (!platform::WriteFileAtomic(installedDir_ / L"engine_files.sha256", *plan.listHash, &err)) {
            log::Warn("プラグインの確認の印を書けませんでした: {}", err);
        }
    }
    return copied;
}

bool Plugins::Uninstall(const PluginId& id, std::string* error) {
    // 先に名前を変えてどける: それが失敗しても (ファイルが別の所で開かれている) 何も変わらない。
    // その場で消すと途中で止まり、plugin.json の無いプラグインが残るかもしれない。
    // 名前を変えたフォルダーのうち消せなかったものは、次の起動でもう一度消す (RemoveLeftovers)。
    const fs::path folder = FolderOf(installedDir_, id);
    const fs::path aside = WithSuffix(folder, L".removing");
    std::error_code ec;
    fs::remove_all(aside, ec);
    fs::rename(folder, aside, ec);
    if (ec) {
        if (error) *error = TrU8F("「{}」を削除できませんでした: {}", DisplayName(id), FsError(ec));
        return false;
    }
    fs::remove_all(aside, ec);
    if (ec) log::Warn("削除したプラグインのファイルが一部残りました (次の起動で消します): {} ({})", PathToUtf8(aside), FsError(ec));
    log::Info("プラグインを削除しました: {} ({})", DisplayName(id), id.Text());
    return true;
}

}  // namespace rm::editor

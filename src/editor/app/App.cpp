#include "editor/app/App.h"
#include "editor/project/Templates.h"
#include "editor/project/Project.h"
#include "editor/app/Paths.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "base/Version.h"
#include "editor/hub/HubScreen.h"
#include "editor/plugin/PluginDownload.h"
#include "platform/Http.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/ThemeSettings.h"
#include "editor/widgets/ThemeFile.h"
#include "editor/widgets/Widgets.h"
#include "editor/shell/EditorScreen.h"
#include "platform/Crash.h"
#include "platform/GpuProfiler.h"
#include "platform/PenInput.h"
#include "platform/Shell.h"

#include <ctime>
#include <format>
#include <tuple>
#include <algorithm>

namespace rm::editor {

namespace {

// 要求は、ウィンドウに *送られた* メッセージ (taskkill や Windows のシャットダウンによる
// WM_CLOSE) から来ることがある。送られたメッセージは GetMessage の中で処理され、GetMessage は
// そのまま待ち続ける。だから要求は、次の無関係なメッセージまで待たされる。何もしないメッセージを
// post して、ループを起こす。
void WakeMessageLoop() { PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0); }

}  // namespace

App::App() = default;

int App::RunExportCheck(const LaunchOptions& options) {
    // テンプレートから作ったプロジェクト (--new-from-template / --export-template)。
    auto makeProject = [&](const std::vector<std::wstring>& args, std::filesystem::path* file) {
        const std::string author = WideToUtf8(args[0]), plugin = WideToUtf8(args[1]), id = WideToUtf8(args[2]);
        const std::filesystem::path work = args[3];
        const TemplateTree& tree = plugins_.Templates();
        size_t node = static_cast<size_t>(-1);
        for (size_t i = 0; i < tree.nodes.size(); ++i) {
            const ProjectTemplate* t = tree.At(i);
            if (t && t->id == id && ((!t->plugin && author.empty()) || (t->plugin && t->plugin->author == author && t->plugin->name == plugin))) node = i;
        }
        if (node == static_cast<size_t>(-1)) {
            log::Error("書き出しの確かめ: テンプレートがありません: {} / {} / {}", author, plugin, id);
            return false;
        }
        std::vector<PluginId> unavailable;
        if (const auto plan = plugins_.TemplateInstallPlan(node, &unavailable); !plan.empty()) {
            std::string err;
            if (!InstallPlugins(plan, &err)) {
                log::Error("書き出しの確かめ: プラグインを入れられません: {}", err);
                return false;
            }
        }
        std::error_code ec;
        std::filesystem::remove_all(work / L"Project", ec);
        std::filesystem::create_directories(work, ec);
        std::string err;
        auto project = CreateProject(work, "Project", *plugins_.Templates().At(node), &err);
        if (!project) {
            log::Error("書き出しの確かめ: プロジェクトを作れません: {}", err);
            return false;
        }
        *file = project->file;
        log::Info("書き出しの確かめ: プロジェクトを作りました: {}", PathToUtf8(*file));
        return true;
    };
    // 書き出したプロジェクト (--export / --export-template): ウィンドウなしで開き、各ソフトのデータを読む。
    auto exportProject = [&](const std::filesystem::path& file, const std::filesystem::path& out) {
        std::string err;
        auto project = LoadProject(file, &err);
        if (!project) {
            log::Error("書き出しの確かめ: {}", err);
            return false;
        }
        // プロジェクトが記録したプラグインで、まだ入っていないもの (と、その前提とつなぎ) を入れる。エディターで
        // 開くときに「入れて開く」を出すのと同じ (ここはウィンドウが無いので、聞かずに入れる)。
        if (const auto recorded = ParsePluginIdList(project->doc.Get("plugins"), nullptr)) {
            std::vector<PluginId> plan;
            for (const PluginId& id : *recorded) {
                if (plugins_.IsEnabled(id)) continue;
                std::vector<PluginId> unavailable;
                for (const PluginId& p : plugins_.InstallPlan(id, &unavailable)) {
                    if (std::find(plan.begin(), plan.end(), p) == plan.end()) plan.push_back(p);
                }
            }
            if (!plan.empty() && !InstallPlugins(plan, &err)) {
                log::Error("書き出しの確かめ: プラグインを入れられません: {}", err);
                return false;
            }
        }
        EditorScreen editor(*this, std::move(*project));
        if (!editor.ExportForCheck(out, &err)) {
            log::Error("書き出しの確かめ: 書き出せませんでした: {}", err);
            return false;
        }
        log::Info("書き出しの確かめ: 書き出しました: {}", PathToUtf8(out));
        return true;
    };
    std::filesystem::path file;
    if (options.newFromTemplate.size() == 4) return makeProject(options.newFromTemplate, &file) ? 0 : 1;
    if (options.exportProject.size() == 2) return exportProject(options.exportProject[0], options.exportProject[1]) ? 0 : 1;
    if (options.exportTemplate.size() == 4) {
        if (!makeProject(options.exportTemplate, &file)) return 1;
        return exportProject(file, std::filesystem::path(options.exportTemplate[3]) / L"Game") ? 0 : 1;
    }
    log::Error("書き出しの確かめ: 引数が足りません");
    return 2;
}
App::~App() = default;

int App::Run(const LaunchOptions& options) {
    if (!gfx_.Init()) {
        MessageBoxW(nullptr, Tr(L"グラフィックスを初期化できませんでした (Direct3D 11 / Direct2D)。").c_str(), L"RM Engine", MB_ICONERROR);
        return 1;
    }
    w::InitIcons(gfx_);
    settings_.Load();
    LoadLanguageCatalogs();
    ApplyOptions();
    SetUiThread();
    plugins_.Load(paths::EnginePlugins(), paths::InstalledPlugins(), paths::LegacyInstalledPlugins());
    StartEngineRefresh();  // 新しいエンジン: 入っているプラグインの新しいコピー (このスレッドの外でハッシュを取る)
    LoadLanguageCatalogs();  // (ダウンロードしたプラグインの英語も)
    LoadThemes();
    ApplyOptions();  // 選んだテーマはパックのものかもしれない
    if (!options.exportTemplate.empty() || !options.newFromTemplate.empty() || !options.exportProject.empty()) return RunExportCheck(options);
    crashDialog_ = true;
    ApplyOptions();  // (落ちた時の知らせの文)
    StartCatalog();  // ダウンロードできるプラグインの一覧 (立ち上げたときだけ)
    if (!options.projectFile.empty()) {
        RequestOpenProject(options.projectFile);
    } else {
        RequestHub();
    }
    ApplyPending();
    if (const auto report = platform::TakeLastCrashReport(paths::CrashFolder()); !report.empty()) {
        log::Warn("前に RM Engine が止まりました。記録: {} (同じ名前の .dmp を Visual Studio で開くと、止まった所が分かります)", PathToUtf8(report));
    }

    // ウィンドウ用のログ (キューに入れるシンク) はここ、このスレッドで渡す。別のスレッドで書いた
    // ログは、ループを起こしてここに回す。
    const DWORD uiThread = GetCurrentThreadId();
    log::SetWake([uiThread] { PostThreadMessageW(uiThread, WM_NULL, 0, 0); });
    log::DeliverQueued();
    MSG msg;
    while (running_ && GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        log::DeliverQueued();
        RunPostedToUi();  // 時間のかかるディスク作業 (Worker) の結果。フレームとフレームの間に
        ApplyPending();
    }
    log::SetWake({});
    if (screen_) screen_->Close();
    screen_.reset();
    platform::GpuProfiler::Get().Release();  // (GPU より先に)
    return 0;
}

void App::RequestOpenProject(const std::filesystem::path& file, bool skipNotice) {
    pending_ = Pending::OpenProject;
    pendingFile_ = file;
    pendingSkipNotice_ = skipNotice;
    WakeMessageLoop();
}

void App::RequestInstallAndReopen(std::vector<PluginId> ids, const std::filesystem::path& project) {
    pending_ = Pending::InstallAndReopen;
    pendingInstall_ = std::move(ids);
    pendingFile_ = project;
    WakeMessageLoop();
}

bool App::InstallPlugins(const std::vector<PluginId>& ids, std::string* error) {
    const bool ok = plugins_.Install(ids, error);
    ReloadPlugins();
    return ok;
}

bool App::UninstallPlugin(const PluginId& id, std::string* error) {
    const bool ok = plugins_.Uninstall(id, error);
    ReloadPlugins();
    return ok;
}

void App::RequestHub(std::string errorMessage) {
    pending_ = Pending::Hub;
    pendingMessage_ = std::move(errorMessage);
    WakeMessageLoop();
}

void App::RequestQuit() {
    pending_ = Pending::Quit;
    WakeMessageLoop();
}

void App::LoadLanguageCatalogs() {
    // 核の英語 (<exe>/Lang/en.json) と各プラグインの英語 (<exe>/Plugins/<author>/<name>/lang/en.json)。
    // エンジン自身のコピーを使う。プラグインのコードはこの exe に組み込まれているので、文字もそれに合う。
    lang::Catalog& en = lang::EnglishCatalog();
    en.Clear();
    std::vector<std::filesystem::path> files{paths::LangFolder() / L"en.json"};
    std::error_code ec;
    for (std::filesystem::directory_iterator a(paths::EnginePlugins(), ec), end; !ec && a != end; a.increment(ec)) {
        std::error_code ec2;
        for (std::filesystem::directory_iterator n(a->path(), ec2), end2; !ec2 && n != end2; n.increment(ec2)) {
            files.push_back(n->path() / L"lang" / L"en.json");
        }
    }
    // ダウンロードしたプラグイン (exe に無い物と、エンジンの写しより新しい物) は、入れた写しの英語。
    for (const Plugins::Entry& e : plugins_.Entries()) {
        if (e.downloaded) files.push_back(plugins_.InstalledFolder(e.status.id) / L"lang" / L"en.json");
    }
    size_t count = 0;
    for (const auto& file : files) {
        std::error_code e3;
        if (!std::filesystem::exists(file, e3)) continue;
        std::string err;
        auto bytes = platform::ReadFileBytes(file, &err);
        json::ParseError pe;
        auto doc = bytes ? json::Parse(*bytes, &pe) : std::nullopt;
        if (!doc) {
            log::Warn("英語の表を読めませんでした: {}", PathToUtf8(file));
            continue;
        }
        count += en.Add(*doc);
    }
    log::Info("英語の表: {} 個", count);
}

void App::StartEngineRefresh() {
    const auto candidates = plugins_.InstalledAndAvailable();
    engineWorker_.Run([this, list = paths::FileList(), available = plugins_.AvailableDir(), installed = plugins_.InstalledDir(),
                       candidates](std::stop_token, const Worker::Post& post) {
        Plugins::EngineRefreshPlan plan = Plugins::PlanEngineRefresh(list, available, installed, candidates);
        if (!plan.looked) return;
        post([this, plan = std::move(plan)] {
            engineRefresh_ = plan;
            ApplyEngineRefreshIfReady();
        });
    });
}

void App::ApplyEngineRefreshIfReady() {
    // エディターを開いていない間だけ。ワークスペースは、Reload が作り直すプラグインの登録簿を指している。
    if (!engineRefresh_ || !dynamic_cast<HubScreen*>(screen_.get())) return;
    const Plugins::EngineRefreshPlan plan = std::move(*engineRefresh_);
    engineRefresh_.reset();
    if (!plugins_.ApplyEngineRefresh(plan).empty()) {
        LoadThemes();
        ApplyOptions();
    }
}

void App::ReloadPlugins() {
    plugins_.Reload();
    LoadLanguageCatalogs();
    LoadThemes();
    ApplyOptions();
}

void App::StartCatalog() {
    std::string url = kPluginIndexUrl;
    wchar_t* over = nullptr;
    size_t overLen = 0;
    if (_wdupenv_s(&over, &overLen, kPluginIndexEnv) == 0 && over) {
        if (*over) url = WideToUtf8(over);  // (試すとき: 別の URL かローカルの index.json)
        free(over);
    }
    catalog_ = {};
    catalog_.url = url;
    catalogWorker_.Run([this, url](std::stop_token stop, const Worker::Post& post) {
        platform::FetchResult r = platform::Fetch(url, kMaxIndexBytes, stop);
        post([this, r = std::move(r)] {
            // 一覧の欄 (「読んでいます…」) を描き直す。InvalidateRect は描くのを頼むだけで、描くのはこの後。
            if (screen_) screen_->Invalidate();
            if (!r.body) {
                catalog_.state = PluginCatalog::State::Failed;
                catalog_.error = DescribeFetch(r);
                log::Warn("ダウンロードできるプラグインの一覧を読めませんでした: {} ({})", catalog_.url, WideToUtf8(catalog_.error));
                return;
            }
            json::ParseError pe;
            std::string err;
            const auto doc = json::Parse(*r.body, &pe);
            auto index = doc ? ParsePluginIndex(*doc, &err) : std::nullopt;
            if (!doc) err = TrU8F("JSON が壊れています ({} 行 {} 文字目: {})", pe.line, pe.column, pe.message);
            if (!index) {
                catalog_.state = PluginCatalog::State::Failed;
                catalog_.error = Utf8ToWide(err);
                log::Warn("ダウンロードできるプラグインの一覧を読めませんでした: {} ({})", catalog_.url, err);
                return;
            }
            for (const std::string& s : index->skipped) log::Warn("プラグインの一覧: {}", s);
            log::Info("ダウンロードできるプラグインの一覧を読みました: {} ({} 個)", catalog_.url, index->plugins.size());
            if (EngineUpdateAvailable(*index, kEngineVersion)) log::Info("新しいエンジンがあります: {} (今は {})", index->engine->version, kEngineVersion);
            catalog_.index = std::move(index);
            catalog_.state = PluginCatalog::State::Ready;
        });
    });
}

std::vector<PluginOffer> App::PluginOffersNow() const {
    if (!catalog_.index) return {};
    return PluginOffers(*catalog_.index, plugins_.InstalledManifests(), plugins_.Available(), kEngineVersion);
}

void App::DownloadPlugin(const PluginId& id) {
    if (catalog_.downloading || !catalog_.index) return;
    const std::vector<PluginOffer> offers = PluginOffersNow();
    const auto offer = std::find_if(offers.begin(), offers.end(), [&](const PluginOffer& o) { return o.plugin->id == id; });
    if (offer == offers.end()) return;
    // 前提: 入っていれば何もしない。このエンジンにある物は一緒に入れ、一覧にしか無い物は一緒に落とす。
    const DownloadPlan plan = PlanPluginDownload(*catalog_.index, id, kEngineVersion, [this](const PluginId& req) {
        if (plugins_.IsEnabled(req)) return RequirementPlace::Enabled;
        std::vector<PluginId> unavailable;
        plugins_.InstallPlan(req, &unavailable);
        return unavailable.empty() ? RequirementPlace::Engine : RequirementPlace::Elsewhere;
    });
    if (!plan.missing.empty()) {
        std::wstring names;
        for (const PluginId& m : plan.missing) names += L"\n" + Utf8ToWide(m.Text());
        if (auto* hub = dynamic_cast<HubScreen*>(screen_.get())) {
            hub->ShowError(Tr(L"次の前提プラグインが、このエンジンにもダウンロードの一覧にもありません。") + names, {}, Tr(L"インストールできません"));
        }
        return;
    }
    std::vector<PluginId> withEngine;
    for (const PluginId& req : plan.fromEngine) {
        for (const PluginId& p : plugins_.InstallPlan(req, nullptr)) {
            if (std::find(withEngine.begin(), withEngine.end(), p) == withEngine.end()) withEngine.push_back(p);
        }
    }
    std::vector<DownloadItem> items;
    for (const DownloadStep& s : plan.downloads) {
        const PluginId& pid = s.plugin->id;
        items.push_back({pid, s.package->version, s.package->sha256, ResolveUrl(catalog_.url, s.package->url), s.package->size,
                         paths::InstalledPlugins() / L".downloads" / PathFromUtf8(pid.author + "." + pid.name)});
        log::Info("プラグインを落としています: {} 版 {} ({})", pid.Text(), s.package->version, items.back().url);
    }
    catalog_.downloading = id;
    catalog_.progress = 0;
    catalog_.progressStep = 0;
    catalog_.progressCount = items.size();
    catalog_.progressName = items.empty() ? std::string() : items.front().id.Text();
    downloadWorker_.Run([this, id, items, withEngine](std::stop_token stop, const Worker::Post& post) {
        std::vector<uint64_t> sizes;
        for (const DownloadItem& it : items) sizes.push_back(it.size);
        FinishedDownload done{id, {}, {}, withEngine};
        for (size_t i = 0; i < items.size(); ++i) {
            const DownloadItem& it = items[i];
            float shown = -1;
            auto progress = [&](uint64_t got) {
                const float f = DownloadFraction(sizes, i, got);
                if (f - shown < 0.01f && f < 1.f) return;  // (1% ごとに知らせる: UI を埋めない)
                shown = f;
                post([this, f, i, name = it.id.Text()] {
                    catalog_.progress = f;
                    catalog_.progressStep = i;
                    catalog_.progressName = name;
                    if (screen_) screen_->Invalidate();
                });
            };
            PackageFetch r = FetchPackage(it.url, it.size, it.sha256, it.folder, stop, progress);
            if (r.fail != PackageFetch::Fail::None) {
                // だめだった物の名前と理由 (言葉にするのは UI スレッドで)。落とし終えた前の物も置かずに捨てる。
                std::vector<DownloadItem> fetched = std::move(done.items);
                fetched.push_back(it);
                post([this, id, withEngine, fetched = std::move(fetched), name = it.id.Text(), r = std::move(r)] {
                    FinishedDownload failed{id, fetched, {}, withEngine};
                    failed.error = DescribePackageFetch(r);
                    if (name != id.Text()) failed.error = TrF(L"前提プラグイン {} : {}", Utf8ToWide(name), failed.error);
                    finishedDownload_ = std::move(failed);
                    ApplyDownloadIfReady();
                });
                return;
            }
            done.items.push_back(it);
        }
        post([this, done = std::move(done)] {
            finishedDownload_ = std::move(done);
            ApplyDownloadIfReady();
        });
    });
}

void App::ApplyDownloadIfReady() {
    // エディターを開いていない間だけ (Reload がプラグインの登録簿を作り直す)。
    auto* hub = dynamic_cast<HubScreen*>(screen_.get());
    if (!finishedDownload_ || !hub) return;
    FinishedDownload d = std::move(*finishedDownload_);
    finishedDownload_.reset();
    catalog_.downloading.reset();
    catalog_.progress = 0;
    catalog_.progressCount = 0;
    auto discard = [&] {
        std::error_code ec;
        for (const DownloadItem& it : d.items) std::filesystem::remove_all(it.folder, ec);
    };
    if (!d.error.empty()) {
        discard();
        log::Warn("プラグインを落とせませんでした: {} ({})", d.id.Text(), WideToUtf8(d.error));
        hub->ShowError(d.error, {}, Tr(L"ダウンロードできませんでした"));
        return;
    }
    // このエンジンにある前提 → 落とした前提 (前提が先) → 押した物。1 つでもだめなら、そこで止める
    // (置けた前提は残る: 入れた物として使える)。
    std::string err;
    bool ok = d.requirements.empty() || plugins_.Install(d.requirements, &err);
    for (size_t i = 0; ok && i < d.items.size(); ++i) {
        const DownloadItem& it = d.items[i];
        json::Value marker = json::Value::MakeObject();
        marker.Set("source", "download");
        marker.Set("version", it.version);
        marker.Set("sha256", it.sha256);
        marker.Set("url", it.url);
        ok = plugins_.InstallDownloaded(it.id, it.folder, marker, &err);
    }
    ReloadPlugins();
    if (!ok) {
        discard();
        log::Warn("落としたプラグインを置けませんでした: {} ({})", d.id.Text(), err);
        hub->ShowError(Utf8ToWide(err), {}, Tr(L"インストールできませんでした"));
    }
}

namespace {

// ソフトを立ち上げた時の日時。最初に聞いた時のまま (季節で切り替えるテーマは、立ち上げた日付と時刻で決まる)。
const std::tm& LaunchTime() {
    static const std::tm when = [] {
        const std::time_t now = std::time(nullptr);
        std::tm local{};
        if (localtime_s(&local, &now) != 0) local.tm_hour = 12;  // (読めないとき: 1 月の昼)
        return local;
    }();
    return when;
}
int LaunchMonth() { return LaunchTime().tm_mon + 1; }  // 1 .. 12
int LaunchHour() { return LaunchTime().tm_hour; }      // 0 .. 23

}  // namespace

void App::LoadThemes() {
    theme::SetPackThemes({});  // 組み込みの 3 つだけ。パックを読む間
    const auto ornaments = plugins_.Registry().Contributions<w::OrnamentInfo>(w::kOrnamentPoint);
    const auto settings = plugins_.Registry().Contributions<w::ThemeSettingsInfo>(w::kThemeSettingsPoint);
    std::vector<theme::ThemeInfo> themes;
    int group = 0;
    for (const Plugins::Entry& e : plugins_.Entries()) {
        if (e.status.state != PluginState::Enabled) continue;
        std::vector<std::filesystem::path> files;
        std::error_code ec;
        for (std::filesystem::directory_iterator it(plugins_.InstalledFolder(e.status.id) / L"themes", ec), end; !ec && it != end;
             it.increment(ec)) {
            if (it->path().extension() == L".json") files.push_back(it->path());
        }
        if (files.empty()) continue;
        std::vector<theme::ThemeFromFile> pack;
        for (const auto& file : files) {
            std::string err;
            auto bytes = platform::ReadFileBytes(file, &err);
            json::ParseError pe;
            auto doc = bytes ? json::Parse(*bytes, &pe) : std::nullopt;
            auto t = doc ? theme::ParseThemeFile(*doc, &err) : std::nullopt;
            if (!t) {
                log::Warn("テーマのファイルを読めませんでした: {} ({})", PathToUtf8(file), doc ? err : "JSON ではありません");
                continue;
            }
            pack.push_back(std::move(*t));
        }
        std::sort(pack.begin(), pack.end(), [](const auto& a, const auto& b) { return std::tie(a.order, a.info.id) < std::tie(b.order, b.info.id); });
        ++group;
        for (theme::ThemeFromFile& t : pack) {
            const auto same = [&](const theme::ThemeInfo& o) { return o.id == t.info.id; };
            if (std::any_of(theme::Themes().begin(), theme::Themes().end(), same) || std::any_of(themes.begin(), themes.end(), same)) {
                log::Warn("テーマの id が重なっています (後のほうを使いません): {} ({})", t.info.id, e.status.id.Text());
                continue;
            }
            if (!t.ornament.empty()) {
                // その絵: 同じプラグインのコードがその名前で出す。
                for (const auto& o : ornaments) {
                    if (o.plugin == e.status.id && t.ornament == o.item->name) t.info.ornament = o.item;
                }
                if (!t.info.ornament) log::Warn("テーマ {} の絵 \"{}\" がありません ({})", t.info.id, t.ornament, e.status.id.Text());
            }
            // パックが自分で持つ色 (マイカラー): テーマのファイルの色の上に重ねる。
            for (const auto& s : settings) {
                if (s.plugin == e.status.id && t.info.id == s.item->themeId && s.item->palette && t.info.palette) s.item->palette(*t.info.palette);
            }
            t.info.group = group;
            t.info.pack = Utf8ToWide(e.status.displayName);
            themes.push_back(std::move(t.info));
        }
    }
    // ほかのテーマに従うテーマ (季節で切り替える): 立ち上げた日付の季節の、立ち上げた時刻が朝なら朝用・夜なら夜用のテーマ。
    std::vector<std::string> missing;
    const theme::DayPart part = theme::DayPartOfHour(LaunchHour());
    theme::ResolveFollowing(themes, theme::SeasonOfMonth(LaunchMonth()), part, &missing);
    for (const std::string& id : missing) log::Warn("テーマ {} が従うテーマがありません (使いません)", id);
    for (const theme::ThemeInfo& t : themes) {
        if (t.follow) {
            log::Info("テーマ {}: {} 月の{} ({} 時) なので「{}」", t.id, LaunchMonth(), part == theme::DayPart::Night ? "夜" : "朝",
                      LaunchHour(), WideToUtf8(t.followed));
        }
    }
    log::Info("テーマ: パックから {} 個", themes.size());
    theme::SetPackThemes(std::move(themes));
    // 選んだテーマがもうない (パックを消した、または入れていない): 以後は最初のテーマにして
    // hub.json に書く。パックをもう一度入れても戻らない。古い id (テーマの別名) は
    // そのテーマ本来の id にする。
    Options& o = settings_.GetOptions();
    const theme::ThemeInfo& now = theme::FindTheme(o.theme);
    if (now.id != o.theme) {
        log::Info("選んでいたテーマ {} が無いので、{} にしました", o.theme, now.id);
        o.theme = now.id;
        settings_.Save();
    }
}

void App::ApplyOptions() {
    const Options& o = settings_.GetOptions();
    theme::ApplyTheme(theme::FindTheme(o.theme), platform::SystemPrefersLight());
    lang::SetLanguage(o.language == UiLanguage::English ? lang::Language::English : lang::Language::Japanese);
    if (crashDialog_) platform::SetCrashDialogText(Tr(L"RM Engine が止まりました。記録を書きました:\n{}"));
    if (screen_) screen_->OnLookChanged();
}

namespace {

// エディターの全ウィンドウ (Hub かエディター、そのパネルウィンドウ) をもう一度描く。
void RedrawAllWindows() {
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND h, LPARAM) -> BOOL {
            InvalidateRect(h, nullptr, FALSE);
            return TRUE;
        },
        0);
}

}  // namespace

bool App::RecoverGraphics(ScreenWindow& asking) {
    if (!gfx_.Lost()) return true;
    if (graphicsFailures_ == 0) {
        log::Warn("GPU が使えなくなりました (0x{:08X})。デバイスを作り直します", static_cast<uint32_t>(gfx_.LostReason()));
    }
    if (gfx_.Recreate()) {
        graphicsFailures_ = 0;
        graphicsTold_ = false;
        RedrawAllWindows();
        return true;
    }
    ++graphicsFailures_;
    log::Error("GPU のデバイスを作り直せませんでした ({} 回目)。少ししてからもう一度試します", graphicsFailures_);
    constexpr int kTellAfter = 3;
    if (graphicsFailures_ >= kTellAfter && !graphicsTold_) {
        graphicsTold_ = true;
        // フレームの外 (メッセージボックスは自分でメッセージループを回す)。GPU ではなく Windows が描く。
        asking.Defer([this, hwnd = asking.Hwnd()] {
            ScreenWindow* screen = screen_.get();
            const std::wstring title = Tr(L"GPU が使えません");
            if (screen) {
                const int answer = MessageBoxW(hwnd,
                                               Tr(L"GPU (グラフィックス) が使えなくなり、作り直せませんでした。画面が正しく出ないことがあります。\n\n今の作業を保存しますか? 保存したら、エディターを閉じて開き直してください (PC の再起動が要ることもあります)。").c_str(),
                                               title.c_str(), MB_YESNO | MB_ICONERROR);
                if (answer != IDYES) return;
                const std::optional<bool> saved = screen->SaveWork();
                const std::wstring text = !saved ? Tr(L"保存するものはありません。エディターを閉じて開き直してください。")
                                          : *saved ? Tr(L"保存しました。エディターを閉じて開き直してください。")
                                                   : Tr(L"保存できませんでした。くわしくはコンソールとログを見てください。");
                MessageBoxW(hwnd, text.c_str(), title.c_str(), MB_OK | (saved.value_or(true) ? MB_ICONINFORMATION : MB_ICONERROR));
            }
        });
    }
    return false;
}

void App::SystemThemeChanged() {
    if (!theme::FindTheme(settings_.GetOptions().theme).palette) ApplyOptions();
}

void App::Replace(std::unique_ptr<ScreenWindow> next) {
    std::unique_ptr<ScreenWindow> old = std::move(screen_);
    screen_ = std::move(next);
    if (old) old->Close();  // 新しいウィンドウを出した後に閉じる。アプリのウィンドウが 0 個にならないように
}

void App::ShowHub(const std::string& errorMessage) {
    auto hub = std::make_unique<HubScreen>(*this);
    if (!hub->Open()) {
        MessageBoxW(nullptr, Tr(L"Hub のウィンドウを作れませんでした。").c_str(), L"RM Engine", MB_ICONERROR);
        running_ = false;
        return;
    }
    if (!errorMessage.empty()) hub->ShowError(Utf8ToWide(errorMessage));
    Replace(std::move(hub));
    ApplyEngineRefreshIfReady();  // エディター (開いていれば) はもうない
    ApplyDownloadIfReady();
}

HubScreen* App::EnsureHub() {
    if (auto* hub = dynamic_cast<HubScreen*>(screen_.get())) return hub;
    ShowHub({});
    return dynamic_cast<HubScreen*>(screen_.get());
}

void App::OpenProjectNow() {
    std::string err;
    auto project = LoadProject(pendingFile_, &err);
    std::optional<std::vector<PluginId>> used;
    if (project) {
        used = ParsePluginIdList(project->doc.Get("plugins"), &err);
        if (!used) err = TrU8("プロジェクトファイルの「plugins」の形が正しくありません: ") + err;
    }
    if (!project || !used) {
        log::Error("{}", err);
        if (HubScreen* hub = EnsureHub()) hub->ShowError(Utf8ToWide(err));
        return;
    }
    // 設計 RME_PLATFORM 5-a: 使えないプラグインが記録されているプロジェクトは開かない。
    // そのプラグインなしで保存すると、そのプラグインのデータを失うだけだから。
    std::vector<PluginId> blocking;
    for (const PluginId& id : *used) {
        if (!plugins_.IsEnabled(id)) blocking.push_back(id);
    }
    if (!blocking.empty()) {
        log::Warn("プラグインがそろっていないため、開きません: {}", PathToUtf8(pendingFile_));
        if (HubScreen* hub = EnsureHub()) hub->AskBlockingPlugins(pendingFile_, blocking);
        return;
    }
    // 必要なものが足りない、入っているプラグイン: 開く前に 1 度だけ知らせる (2026-11-04 に決めた)。
    std::vector<PluginId> limited;
    for (const auto& e : plugins_.Entries()) {
        if (e.installed && e.status.state != PluginState::Enabled) limited.push_back(e.status.id);
    }
    if (!limited.empty() && !pendingSkipNotice_ && !settings_.LimitedNoticeHidden(limited)) {
        if (HubScreen* hub = EnsureHub()) hub->AskLimitedPlugins(pendingFile_, limited);
        return;
    }
    // 別の RM Engine で開いている: 2 重には開かない (互いの変更を上書きしてしまう)。
    auto lock = std::make_unique<platform::FileLock>();
    std::string lockErr;
    const auto taken = lock->Take(ProjectLockFile(project->file), &lockErr);
    if (taken == platform::FileLock::Result::HeldByOther) {
        const std::string msg = TrU8F("このプロジェクトは別の RM Engine で開いています。そちらを閉じてから開いてください。\n{}", PathToUtf8(project->file));
        log::Warn("{}", msg);
        if (HubScreen* hub = EnsureHub()) hub->ShowError(Utf8ToWide(msg));
        return;
    }
    if (taken == platform::FileLock::Result::Failed) {
        // 何も書き込めないフォルダー (読み取り専用など): 開くが、守りはしない。
        log::Warn("プロジェクトの印 (ほかの RM Engine で開かないための) を作れませんでした。そのまま開きます: {}", lockErr);
    }
    settings_.Touch(project->file);
    settings_.Save();
    log::Info("プロジェクトを開きます: {}", PathToUtf8(project->file));
    auto editor = std::make_unique<EditorScreen>(*this, std::move(*project));
    editor->AdoptLock(std::move(lock));
    if (!editor->Open()) {
        ShowHub(TrU8("エディターのウィンドウを作れませんでした。"));
        return;
    }
    Replace(std::move(editor));
}

void App::ApplyPending() {
    while (pending_ != Pending::None) {
        const Pending kind = pending_;
        pending_ = Pending::None;
        switch (kind) {
            case Pending::Quit:
                if (screen_) screen_->Close();
                screen_.reset();
                running_ = false;
                return;
            case Pending::Hub:
                ShowHub(pendingMessage_);
                pendingMessage_.clear();
                break;
            case Pending::OpenProject:
                OpenProjectNow();
                break;
            case Pending::InstallAndReopen: {
                std::string err;
                if (!plugins_.Install(pendingInstall_, &err)) {
                    log::Error("{}", err);
                    if (auto* editor = dynamic_cast<EditorScreen*>(screen_.get())) editor->ShowError(Utf8ToWide(err));
                    break;
                }
                // プラグインを読み直す前にエディターを閉じる。ワークスペースは登録簿を指しているから。
                if (screen_) screen_->Close();
                screen_.reset();
                ReloadPlugins();
                RequestOpenProject(pendingFile_, true);
                break;
            }
            case Pending::None: break;
        }
    }
}

}  // namespace rm::editor

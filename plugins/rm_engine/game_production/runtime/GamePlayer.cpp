#include "rm_engine/game_production/runtime/GamePlayer.h"

#include "base/Profiler.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "game/Player.h"
#include "platform/Win.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/DebugTextDraw.h"
#include "rm_engine/game_production/runtime/GameDraw.h"
#include "rm_engine/game_production/runtime/LocalTime.h"
#include "rm_engine/game_production/runtime/PlayerOptions.h"
#include "rm_engine/game_production/runtime/PhotoCapture.h"
#include "rm_engine/game_production/runtime/DataAssets.h"
#include "rm_engine/game_production/runtime/PhotoMode.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Register.h"
#include "rm_engine/game_production/runtime/SceneFile.h"
#include "rm_engine/game_production/runtime/ScriptOptions.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_production/runtime/ScreenFinish.h"
#include "rm_engine/game_production/runtime/TransitionDraw.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <optional>
#include <unordered_map>
#include <utility>

namespace rm::game_production {

namespace {

class GameFromProject final : public game::Game {
public:
    explicit GameFromProject(game::Host& host) : host_(host) {}

    // 窓を作る前: game.json とゲームの設定だけ (窓の形・タイトル)。残りは Load (起動のロゴを見せている間)。
    bool Open(std::string* error) override {
        auto fail = [&](std::string msg) {
            if (error) *error = std::move(msg);
            return false;
        };
        std::string err;
        const auto text = host_.Read(kGameDataPath, &err);
        if (!text) return fail(err);
        json::ParseError pe;
        doc_ = json::Parse(*text, &pe);
        if (!doc_ || doc_->Get("kind").AsString() != kGameDataKind) return fail("ゲームのデータ (game.json) が壊れています");
        if (doc_->Get("format").AsInt(0) > kGameDataFormat) return fail("新しい版のエンジンで書き出したゲームです");
        reflect::Warnings warnings;
        settings_.parts.SetTypes(GameSettingTypes(host_.Registry()));  // (プラグインが足すゲームの設定の欄)
        LoadGameSettings(settings_, doc_->Get("settings"), &unknowns_, &warnings);
        for (const auto& w : warnings) host_.Log(1, "ゲームの設定: " + w);
        if (const std::string& title = doc_->Get("title").AsString(); !title.empty()) host_.SetTitle(title);
        for (const auto& [guid, path] : doc_->Get("assets").Members()) assets_[guid] = path.AsString();
        // セーブと写真の場所: %LOCALAPPDATA%\<exe name>\Saves。
        // 長いパスでも切れないように、入りきるまで伸ばす (切れるとセーブのフォルダ名が変わる - 2026-12-04)。
        std::wstring exe(MAX_PATH, L'\0');
        DWORD n = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
        while (n != 0 && n >= exe.size() && exe.size() < 32768) {
            exe.resize(exe.size() * 2);
            n = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
        }
        exe.resize(std::min<size_t>(n, exe.size()));
        world_.saveFolder = GameSaveFolder(std::filesystem::path(exe).stem().native());
        world_.photoFolder = GamePhotoFolder(std::filesystem::path(exe).stem().native());  // (フォトモードの写真: ピクチャ\<ゲーム>)
        // 遊ぶ人の設定 (options.json: 画面・アクセシビリティ …)。組はプラグインが出す (PlayerOptions.h)。窓の形もここにあるので、窓より先に。
        world_.registry = &host_.Registry();
        std::string why;
        if (!world_.StartOptions(settings_, &why)) host_.Log(1, "遊ぶ人の設定 (options.json) を読めません: " + why);
        displaySeen_ = world_.options.Version();
        cover_ = settings_.display.mode;
        world_.screenSizes = [this] { return WindowSizes(host_.WindowRoom(), settings_.display); };
        return true;
    }

    bool Load(std::string* error) override {
        auto fail = [&](std::string msg) {
            if (error) *error = std::move(msg);
            return false;
        };
        if (!doc_) return fail("ゲームのデータ (game.json) を先に開いていません");
        std::string err;
        const json::Value* doc = &*doc_;

        // プラグインが出す部品の型 (そのランタイム側) と、スクリプト (Scripts.dll) の型。
        std::vector<const reflect::TypeDesc*> types, multiple;
        for (const auto& c : host_.Registry().Contributions<ComponentInfo>(kComponentPoint)) {
            const reflect::TypeDesc* t = &c.item->type();
            if (std::find(types.begin(), types.end(), t) != types.end()) continue;
            types.push_back(t);
            if (c.item->multiple) multiple.push_back(t);
        }
        world_.parts = ScriptApiParts(host_.Registry());
        world_.log = [this](int level, std::string_view t) { host_.Log(level, t); };
        // デバッグの線の置き場 (デバッグコンソールの lines)。rm::Debug の線 (world_.debug) は、コンソールが「lines script on」で
        // ここに向けるまで何もしない (配るゲームにスクリプトの線が出ない)。
        world_.hostLines = &lines_;
        // キー、マウスのボタン、ゲームパッド: ゲームのウィンドウが前にあるときだけ (他のアプリに打った
        // キーでゲームが動くことはない - エディターの Play と同じ)。アクション名で読む。
        world_.readInput = [this] { return input_.Read(); };
        world_.actions = &settings_.input;
        world_.keyboardPlayer = std::clamp(settings_.keyboardPlayer - 1, 0, kPlayers - 1);
        world_.confirm = settings_.confirmButton;
        world_.padStyle = settings_.padStyle;
        world_.vibrate = [this](int player, float low, float high, float seconds) { input_.Vibrate(player, low, high, seconds); };
        world_.defaultTransition = &settings_.transition;  // (演出を指定しないシーンの切り替え)
        world_.layers = &settings_.layers;
        // rm::Spawn(prefab): .rmpak の中の Prefab ファイル (それぞれ 1 回だけ読む)。
        world_.prefab = [this](const AssetRef& ref) -> const json::Value* {
            if (const auto it = prefabs_.find(ref.guid); it != prefabs_.end()) return it->second ? &*it->second : nullptr;
            std::optional<json::Value> doc;
            if (const auto at = assets_.find(ref.guid); at != assets_.end()) {
                std::string err;
                if (const auto bytes = host_.Read(at->second, &err)) {
                    doc = json::Parse(*bytes);
                    if (doc && !IsPrefab(*doc)) doc.reset();
                    if (doc) UpgradePrefab(*doc, host_.Registry());
                }
                if (!doc) host_.Log(1, std::format("Prefab ({}) を読めません {}", at->second, err));
            }
            const std::optional<json::Value>& slot = prefabs_.emplace(ref.guid, std::move(doc)).first->second;
            return slot ? &*slot : nullptr;
        };
        world_.asset = [this](const AssetRef& ref) { return ReadAsset(ref); };
        // データのアセット (rm::Data): 書き出しが入れた .rmdata (Assets/ の: SceneData/ の区画は入らない) と、スクリプトの DLL の型。
        world_.dataAssets = [this] {
            std::vector<DataAssetEntry> out;
            for (const auto& [guid, path] : assets_) {
                if (path.starts_with("SceneData/")) continue;
                if (std::string name = DataAssetName(path); !name.empty()) out.push_back({guid, std::move(name)});
            }
            return out;
        };
        world_.dataType = [this](std::string_view name) { return scripts_.FindDataType(name); };
        world_.dataFile = [this](const std::string& path) {
            std::string err;
            return host_.Read(path, &err);
        };
        // グローバル変数は 初めの値 で (ゲーム全体: 切り替えたシーンも引き継ぐ)。
        {
            std::vector<std::string> told;
            world_.globals.Reset(settings_.globals, &told);
            for (const auto& w : told) host_.Log(1, w);
            world_.random.Seed(NewRandomSeed());  // (rm::Random: ゲームごとに違う並び)
            // プレイヤー自身の割り当て (rm::Input::SaveBindings)。あるときだけ。
            std::string why;
            if (!world_.LoadBindings(&why) && !why.empty()) host_.Log(1, "入力の割り当て (input.json) を読めません: " + why);
        }
        api_ = MakeScriptApi(world_);
        // プラグインのテンプレートのスクリプト (簡易移動 …: exe の中にある) と、プロジェクトのスクリプト (Scripts.dll)。
        for (const std::string& p : scripts_.SetBuiltins(BuiltinScriptsOf(host_.Registry()), api_)) host_.Log(2, p);
        const std::filesystem::path dll = host_.Folder() / game::kScriptsDll;
        std::error_code ec;
        if (std::filesystem::exists(dll, ec)) {
            std::string why;
            if (scripts_.Load(dll, api_, &why)) {
                host_.Log(0, std::format("スクリプト: {} 個", scripts_.Types().size()));
            } else {
                host_.Log(2, "スクリプト (Scripts.dll) を使えません: " + why);
            }
        } else if (scripts_.Loaded()) {
            host_.Log(0, std::format("スクリプト: テンプレートのスクリプト {} 個 (Scripts.dll なし)", scripts_.Types().size()));
        }
        for (const reflect::TypeDesc* t : scripts_.Types()) {
            types.push_back(t);
            multiple.push_back(t);
        }
        scene_.SetComponentTypes(std::move(types), std::move(multiple));
        scene_.SetSettingTypes(SettingTypes(host_.Registry()));

        // ゲームのシーン (一覧の順: Game::LoadScene はこの中で数える) と、最初の 1 つ。
        for (const auto& s : doc->Get("scenes").Items()) {
            scenePaths_.push_back(s.AsString());
            world_.sceneNames.push_back(SceneNameOf(s.AsString()));
            // そのアセット id。ゲームが id で名前を指すとき (ゲーム UI のボタンの シーンを切り替える)。
            std::string id;
            for (const auto& [guid, path] : assets_) {
                if (path == s.AsString()) id = guid;
            }
            world_.sceneIds.push_back(std::move(id));
        }
        // シーンを読む道 (裏で読む: SceneLoad.h。最初のシーン・いつも読むシーンも同じ read と build を通す)。
        loader_.SetHost(LoadHost());
        world_.loader = &loader_;
        world_.alwaysScene = SettingScene(settings_.alwaysScene, "いつも読むシーン");
        world_.loadingScene = SettingScene(settings_.loadingScene, "読み込み中のシーン");
        const json::Value* firstKey = doc->Find("first");
        const size_t first = static_cast<size_t>(std::max<int64_t>(0, (firstKey ? *firstKey : doc->Get("open")).AsInt(0)));
        if (first < scenePaths_.size()) {
            if (!loader_.LoadNow(first, scene_, &err)) return fail(err);
            world_.sceneIndex = static_cast<int>(first);
            NoteSceneLoaded(world_, scene_);  // 世界のセーブ: これ以上の id はゲームの中で作った物・口の印
            StartAlwaysScene(scene_, world_);  // いつも読むシーン (その物は全部「残す」)
        }
        host_.Log(0, std::format("シーン {} 個。最初のシーン: {}", scenePaths_.size(), first < scenePaths_.size() ? world_.sceneNames[first] : std::string("(なし)")));
        cameraTypes_ = CameraTypes(host_.Registry());

        // システムと、ゲームの空間の描画担当。
        runner_.SetSystems(RegisteredSystems(host_.Registry()));
        runner_.SetRegistry(&host_.Registry());
        runner_.SetGlobals(&world_.globals);  // (道の分岐の切り替え: スクリプトと同じグローバル変数を読む)
        runner_.SetSaveFolder(&world_.saveFolder);  // (ゴーストのファイル)
        runner_.SetSettings(&settings_);  // (物理の当たる組み合わせ)
        // システムは、書き出しが入れたままの形で .rmpak からアセットを読む (メッシュコライダー: ベイクしたモデル)。
        runner_.SetAssets({[this](const AssetRef& ref) -> std::optional<std::string> {
                               const auto it = assets_.find(ref.guid);
                               if (it == assets_.end()) return std::nullopt;
                               std::string err;
                               auto bytes = host_.Read(it->second, &err);
                               if (!bytes) host_.Log(1, err);
                               return bytes;
                           },
                           nullptr,
                           [this](std::string_view path) -> std::optional<std::string> {
                               std::string err;
                               auto bytes = host_.Read(std::string(path), &err);
                               if (!bytes) host_.Log(1, err);
                               return bytes;
                           },
                           [this](const AssetRef& ref) {
                               const auto it = assets_.find(ref.guid);
                               return it == assets_.end() ? std::string() : PathToUtf8(PathFromUtf8(it->second).stem());
                           }});
        runner_.SetCamera(SceneCamera(scene_, cameraTypes_, settings_.startCamera.id));
        const GameDrawInfo* chosen = nullptr;
        for (const auto& d : host_.Registry().Contributions<GameDrawInfo>(kGameDrawPoint)) {
            if (!settings_.space.empty() && settings_.space == d.item->space) {
                chosen = d.item;
                break;
            }
            if (!chosen || d.item->order < chosen->order) chosen = d.item;
        }
        if (chosen && chosen->create) drawer_ = chosen->create();
        // 他の空間の描画担当が、その上に自分の層を描く (3D のゲームに重ねる 2D)。
        for (const auto& d : host_.Registry().Contributions<GameDrawInfo>(kGameDrawPoint)) {
            if (d.item != chosen && d.item->create) overlays_.push_back(d.item->create());
        }
        if (!drawer_) host_.Log(1, "このゲームには描くプラグイン (3D / 2D) が入っていないので、背景の色だけを塗ります");
        // 画面全体の上に、空間の後で、その順に描く (ゲーム UI)。
        std::vector<const ScreenDrawInfo*> screens;
        for (const auto& d : host_.Registry().Contributions<ScreenDrawInfo>(kScreenDrawPoint)) screens.push_back(d.item);
        screens.push_back(&DebugTextScreenDraw());  // (rm::Debug::ScreenText: lines script のとき)
        std::stable_sort(screens.begin(), screens.end(), [](const ScreenDrawInfo* a, const ScreenDrawInfo* b) { return a->order < b->order; });
        for (const ScreenDrawInfo* s : screens) {
            if (s->create) screenDrawers_.push_back(s->create());
        }
        screen_ = {static_cast<float>(settings_.display.width), static_cast<float>(settings_.display.height)};
        host_.Log(0, std::format("システム {} 個・エンティティ {} 個", runner_.Systems().size(), scene_.Entities().size()));

        // ゲームが動いている間、プラグインが持っているもの (音: PlayServices.h) - ゲームが終わるまで。
        PlayHost play;
        play.registry = &host_.Registry();
        play.settings = &settings_;
        play.asset = [this](const AssetRef& ref) { return ReadAsset(ref); };
        play.name = [this](const AssetRef& ref) {
            const auto it = assets_.find(ref.guid);
            return it == assets_.end() ? std::string() : PathToUtf8(PathFromUtf8(it->second).filename());
        };
        play.log = [this](int level, std::string_view t) { host_.Log(level, t); };
        services_.Start(std::move(play));
        world_.services = &services_;
        return true;
    }

    // 遊ぶ人の設定の「画面」(選んでいない値はゲームの設定の 画面 と 目標 FPS)。
    game::Display GetDisplay() const override {
        using Mode = game::Display::Mode;
        const DisplayOptions o = DisplayOf(settings_, &world_.options);
        game::Display d;
        d.width = o.width;
        d.height = o.height;
        d.mode = o.mode == ScreenMode::Fullscreen ? Mode::Fullscreen : o.mode == ScreenMode::Borderless ? Mode::Borderless : Mode::Windowed;
        d.vsync = o.vsync;
        d.targetFps = o.targetFps;
        return d;
    }

    // Alt+Enter: 遊ぶ人の設定の「表示のしかた」を変える (設定の画面の値もそろう)。窓が変わるのは Update の終わりの SetDisplay。
    void ToggleFullscreen() override {
        const ScreenMode now = DisplayOf(settings_, &world_.options).mode;
        DisplayOptions next;
        next.mode = ToggledMode(now, cover_);
        if (now != ScreenMode::Windowed) cover_ = now;
        if (!world_.options.SetField(kDisplayOptionGroup, "mode", reflect::Save(reflect::TypeOf<DisplayOptions>(), &next).Get("mode"))) return;
        TellOptionsChanged(world_);
        std::string why;
        if (!world_.SaveOption(kDisplayOptionGroup, "mode", &why)) host_.Log(1, "表示のしかたを options.json に書けませんでした: " + why);
    }

    void Update(double realDt) override {
        // ゲームの時間: 実際の秒数にタイムスケール (rm::SetTimeScale) をかけたもの - スクリプト、システム、
        // パーティクル用。ゲーム UI は実時間で動き続ける (0 のときのポーズメニューも動く)。
        SettleTremors(scene_, &host_.Registry());  // (前のフレームのヒットストップの震えを戻す)
        const double dt = realDt * world_.timeScale;
        movedFor_ += static_cast<float>(dt);
        world_.unscaledDt = static_cast<float>(realDt);
        // カーソル (スクリプトが前のフレームに頼んだもの)。閉じ込められなかった (窓が前にない) ときは放した
        // ことにする: スクリプトの Locked() が false になり、クリックなどでまた SetLocked(true) を呼ぶ。
        const std::optional<Vec2> lockedDelta = host_.CursorFrame(world_.cursorVisible, world_.CursorLocked());
        if (world_.CursorLocked() && !lockedDelta) world_.cursorReleased = true;
        world_.SetPointer(host_.Pointer(), screen_, lockedDelta);
        lines_.BeginFrame(dt);  // (前のフレームの線を消す。その後スクリプトとデバッグコンソールが今回の線を描く)
        // スクリプト (キーを読む)、それからシステムと、その固定ステップ。
        if (scripts_.Loaded()) {
            world_.scene = &scene_;
            world_.dt = static_cast<float>(dt);
            world_.time = runner_.Time();
            world_.camera = runner_.Camera();
            scriptRunner_.Frame(scene_, world_, scripts_, settings_.scriptOrder, static_cast<float>(dt));
            runner_.SetCamera(world_.camera);
        } else {
            world_.ReadInput();  // (ゲーム UI もこれを読む)
        }
        // 固定の刻みごと、物理の前にスクリプトの OnFixedUpdate。
        runner_.Advance(scene_, dt, settings_.fixedTimestep, [&](float step) {
            if (scripts_.Loaded()) scriptRunner_.FixedStep(scene_, world_, scripts_, settings_.scriptOrder, step);
        });
        QueueSystemEvents(world_, runner_.Events());  // (クリップのイベント ...: OnEvent へ)
        // システムの固定ステップがスクリプトに伝えること (物理の接触など)。
        if (scripts_.Loaded()) scriptRunner_.Deliver(scene_, world_, scripts_, settings_.scriptOrder, runner_.Hooks());
        // サービス (音、ゲーム UI など) - 画面、マウス、入力を渡す。サービスが求めるフック (ボタンの OnClick) は
        // 今はスクリプトに渡る。
        std::vector<HookCall> asked;
        PlayFrame pf{scene_, runner_.Camera(), static_cast<float>(realDt)};
        pf.screen = screen_;
        pf.pointer = host_.Pointer();
        const game::Host::PointerPresses presses = host_.TakePointerPresses();
        pf.pointerWentDown = presses.down > 0;
        pf.pointerWentUp = presses.up > 0;
        pf.input = &world_.inputNow;
        pf.inputBefore = &world_.inputBefore;
        pf.actions = &world_.Actions();  // (プレイヤーの割り当て)
        pf.hooks = &asked;
        pf.world = &world_;
        // 打たれた文字 (ゲーム UI の入力欄)。サービスが「打っている」と言えば、ウィンドウが IME をつなぐ。
        const ui::TypedText typed = host_.TakeTyped();
        pf.typed = &typed;
        TextInputAsk textAsk;
        pf.textInput = &textAsk;
        services_.Frame(pf);
        host_.SetTextInput(textAsk.want, textAsk.x, textAsk.y, textAsk.w, textAsk.h);
        if (scripts_.Loaded()) {
            scriptRunner_.Deliver(scene_, world_, scripts_, settings_.scriptOrder, asked);
        } else {
            world_.events.clear();  // (受け取るスクリプトが無い)
        }
        if (std::exchange(displaySeen_, world_.options.Version()) != world_.options.Version()) host_.SetDisplay(GetDisplay());
        if (std::exchange(world_.quitAsked, false)) {
            host_.Log(0, "ゲームを終わります");
            host_.Quit();
        }
        // スクリプトが頼んだシーン (Game::LoadScene): ここで、フレームの合間に切り替える。
        const std::string from = world_.sceneIndex >= 0 ? world_.sceneNames[static_cast<size_t>(world_.sceneIndex)] : std::string();
        std::string err;
        const SceneSwitch sw = SwitchAskedScene(scene_, world_, scriptRunner_, scripts_, settings_.scriptOrder, {}, &err);  // (裏で読んだシーン: loader_)
        if (sw == SceneSwitch::Switched) {
            services_.SceneSwitched(world_.switchedKept);  // (残す物の音は鳴り続ける)
            runner_.SetCamera(SceneCamera(scene_, cameraTypes_, settings_.startCamera.id));
            host_.Log(0, std::format("シーンを切り替えました: {} → {} (エンティティ {} 個)", from, world_.sceneNames[static_cast<size_t>(world_.sceneIndex)],
                                     scene_.Entities().size()));
        } else if (sw == SceneSwitch::Failed) {
            host_.Log(2, "シーンを切り替えられません: " + err);
        }
        ApplyTremors(scene_, &host_.Registry());  // (ヒットストップの震え: 描く絵だけ)
    }

    void Draw(ID2D1DeviceContext* dc, float width, float height) override {
        // 裏で読んだシーンの準備 (GPU に上げる・音を開く): 描くときと同じ関数で、1 フレームに 4 ms まで。
        if (loader_.Busy()) {
            RM_PROFILE("裏で読んだシーンの準備", profile::Category::Draw);
            loader_.Prepare([&](const Scene& s, double until) {
                PrepareCount n;
                GameDrawFrame pf{s, 0, settings_.clearColor, host_.Graphics(), dc, width, height, [this](const AssetRef& ref) { return ReadAsset(ref); },
                                 [this](std::string_view path) { return ReadFile(path); }};
                pf.registry = &host_.Registry();
                pf.pictures = &pictures_;  // (映す絵を貼るマテリアル)
                if (drawer_) n += drawer_->Prepare(pf, until);
                for (const auto& o : overlays_) n += o->Prepare(pf, until);
                n += services_.Prepare(s, until);
                return n;
            });
        }
        pictures_.BeginFrame(host_.Graphics());
        if (!drawer_) {
            const Color c = settings_.clearColor;
            dc->Clear(D2D1::ColorF(c.r, c.g, c.b, 1));
            DrawScreen(dc, width, height);
            return;
        }
        GameDrawFrame f{scene_, runner_.Camera(), settings_.clearColor, host_.Graphics(), dc, width, height,
                        [this](const AssetRef& ref) { return ReadAsset(ref); }, [this](std::string_view path) { return ReadFile(path); }};
        f.registry = &host_.Registry();
        f.dt = std::exchange(movedFor_, 0.f);
        // 何をどこに描くか (画面分け・重ねる枠・映す絵: ScreenViews.h)。分けた画面のすき間とカメラの無い枠は黒。
        views_ = ScreenViews(scene_, host_.Registry(), runner_.Camera(), {width, height});
        f.views = views_;
        f.pictures = &pictures_;
        if (PlayerAreas(scene_.Setting<SplitScreen>(), {width, height}).size() > 1) FillSplitGaps(dc, 0, 0, width, height);
        f.debug = lines_.Empty() ? nullptr : &lines_;
        f.settings = &settings_;  // (プラグインの欄: ドット絵の「ドットの画面」)
        f.options = &world_.options;
        {
            RM_PROFILE("シーンを描く", profile::Category::Draw);
            drawer_->Draw(f);
        }
        {
            RM_PROFILE("重ねて描く物", profile::Category::Draw);
            for (const auto& o : overlays_) o->DrawOverlay(f);
        }
        // 撮る (フォトモード): ゲームの絵だけ (ゲーム UI の前)。
        TakeAskedPhoto(world_, dc, host_.Graphics().Wic(), 0, 0, width, height, [this](int level, std::string_view t) { host_.Log(level, t); });
        DrawScreen(dc, width, height);
    }

    // ゲーム UI など、すべての上に: ウィンドウがゲームの画面になる。その上にシーンの切り替えの演出 (エディターの
    // ゲームビューと同じ 1 本: TransitionDrawer)。
    void DrawScreen(ID2D1DeviceContext* dc, float width, float height) {
        RM_PROFILE("画面の上 (ゲーム UI・切り替えの演出)", profile::Category::Draw);
        screen_ = {width, height};
        ScreenDrawFrame f{scene_, settings_, host_.Graphics(), dc, 0, 0, width, height, screen_,
                          [this](const AssetRef& ref) { return ReadAsset(ref); }, true};
        f.registry = &host_.Registry();
        f.pictures = &pictures_;
        f.services = &services_;  // (デバッグコンソールが自分の中身を描く)
        f.debug = &lines_;        // (rm::Debug::ScreenText: lines script のとき)
        if (!world_.uiHidden) {  // (フォトモードの「UI を隠す」)
            for (const auto& s : screenDrawers_) s->Draw(f);
        }
        transition_.Draw(f, world_.transition);
        // 一番最後に: 画面のフラッシュと色覚の補正 (エディターのゲームビューと同じ 1 本: ScreenFinishDrawer)。
        const Color flash = FlashColor(world_.flash, world_.unscaledTime, FlashScale());
        if (flash.a > 0 && !toldFlash_) {
            toldFlash_ = true;
            host_.Log(0, std::format("画面のフラッシュ: 光らせました (点滅の倍率 {:.0f}%)", FlashScale() * 100));
        }
        if (finish_.Draw(f, flash, FinishMatrix(ScreenColor(), ColorVision::None)) && !toldColor_) {
            toldColor_ = true;
            host_.Log(0, "色覚の補正: 画面の最後に色の行列を掛けました");
        }
    }

    void Stop() override {
        ResetSceneLoading(world_);  // (読みかけを捨てる: 裏のスレッドは止めて待つ)
        if (scripts_.Loaded()) scriptRunner_.Stop(scene_, world_, scripts_, settings_.scriptOrder);
        input_.StopVibration();
        world_.services = nullptr;
        services_.Stop();  // (すべての音が止まる)
    }

private:
    // アセットのバイト列: 書き出しがそのために .rmpak に入れたもの (ベイクしたものか、ファイルそのもの)。裏で読んだ
    // シーンのもの (SceneLoader が先に読んだ物) があればそれ。
    std::optional<std::string> ReadAsset(const AssetRef& ref) {
        if (auto cached = loader_.CachedAsset(ref.guid)) return cached;
        const auto it = assets_.find(ref.guid);
        if (it == assets_.end()) return std::nullopt;
        std::string err;
        auto bytes = host_.Read(it->second, &err);
        if (!bytes) host_.Log(1, err);
        return bytes;
    }
    // ゲームの中のファイルをパスで (焼いたモデルの絵 …)。同じく、先に読んだ物があればそれ。
    std::optional<std::string> ReadFile(std::string_view path) {
        if (auto cached = loader_.CachedFile(path)) return cached;
        std::string err;
        auto bytes = host_.Read(path, &err);
        if (!bytes) host_.Log(1, err);
        return bytes;
    }

    // ゲームの設定が指すシーン (いつも読むシーン・読み込み中のシーン) の一覧での位置。一覧に無ければ知らせて -1。
    int SettingScene(const AssetRef& ref, const char* what) {
        if (ref.Empty()) return -1;
        const int at = SceneIndexOf(world_, ref);
        if (at < 0) host_.Log(1, std::format("ゲームの設定の「{}」がゲームのシーンの一覧にないので使いません", what));
        return at;
    }

    // シーンを読む道 (SceneLoad.h)。read / asset / file / deps は裏のスレッドから呼ぶ: .rmpak を読む所 (host_.Read) は
    // 鍵を掛けてあり、assets_ と scenePaths_ は読み込みの後は変わらない。ログは書かない。
    SceneLoadHost LoadHost() {
        SceneLoadHost h;
        h.read = [this](size_t index, std::string* error, std::vector<std::string>&) -> std::optional<json::Value> {
            if (index >= scenePaths_.size()) return std::nullopt;
            const std::string& path = scenePaths_[index];
            std::string err;
            const auto bytes = host_.Read(path, &err);
            auto scene = bytes ? ReadSceneFile(*bytes, &err, &host_.Registry()) : std::nullopt;
            if (!scene && error) *error = std::format("シーン ({}) を読めません: {}", path, err);
            return scene;
        };
        h.asset = [this](const AssetRef& ref) -> std::optional<std::string> {
            const auto it = assets_.find(ref.guid);
            if (it == assets_.end()) return std::nullopt;  // (エンティティの id など: ゲームのアセットではない)
            std::string err;
            return host_.Read(it->second, &err);
        };
        h.file = [this](const std::string& path) {
            std::string err;
            return host_.Read(path, &err);
        };
        h.deps = [this](std::string_view bytes, std::vector<std::string>& out) { out = PreloadFilesOf(host_.Registry(), bytes); };
        h.build = [this](size_t, const json::Value& doc, Scene& into, std::string*) {
            into.SetComponentTypes(scene_.ComponentTypes(), scene_.MultipleTypes());
            into.SetSettingTypes(scene_.SettingTypes());
            reflect::Warnings warnings;
            into.Load(doc, &warnings);
            for (const auto& w : warnings) host_.Log(1, "シーン: " + w);
            return true;
        };
        h.log = [this](int level, std::string_view t) { host_.Log(level, t); };
        return h;
    }

    game::Host& host_;
    // スクリプトの DLL が先: メンバーは逆の順に消えるので、シーン (スクリプトのオブジェクトを持ち、
    // そのコードは DLL の中にある) が、DLL を手放す前になくなる。
    InputReader input_;
    ScriptWorld world_;
    DebugDraw lines_;  // デバッグの線 (world_.hostLines。空間の描き手が描く)
    RmApi api_{};
    ScriptModule scripts_;
    GameSettings settings_;
    ScreenMode cover_ = ScreenMode::Fullscreen;  // Alt+Enter でウィンドウから戻る全画面 (ToggledMode)
    uint64_t displaySeen_ = 0;  // 窓に伝えた遊ぶ人の設定の版 (PlayerOptions::Version)
    reflect::Unknowns unknowns_;
    Scene scene_;
    SystemRunner runner_;
    PlayServices services_;
    std::unordered_map<std::string, std::string> assets_;  // アセット id -> .rmpak の中のパス
    std::optional<json::Value> doc_;  // game.json (Open が読み、Load が残りを使う)
    std::unordered_map<std::string, std::optional<json::Value>> prefabs_;  // rm::Spawn の Prefab、読んだもの (nullopt: Prefab ではない)
    std::vector<std::string> scenePaths_;                   // ゲームのシーン、一覧の順
    std::vector<std::string> cameraTypes_;                  // ゲームが通して見るもの (SceneCamera)
    std::unique_ptr<GameDrawer> drawer_;
    std::vector<std::unique_ptr<GameDrawer>> overlays_;
    std::vector<std::unique_ptr<ScreenDrawer>> screenDrawers_;  // すべての上 (ゲーム UI)
    TransitionDrawer transition_;                                // その上 (シーンの切り替えの演出)
    ScreenFinishDrawer finish_;                                  // 一番最後 (フラッシュ・色覚の補正)
    bool toldFlash_ = false, toldColor_ = false;                 // (ログに 1 回だけ)
    Vec2 screen_{1280, 720};                                    // 最後の Draw のときのウィンドウのサイズ (DIPs)
    std::vector<ScreenView> views_;                             // このフレームに描くもの (GameDrawFrame::views)
    PictureTargets pictures_;                                   // 映す絵の GPU の絵 (描き手が描き、ゲーム UI が読む)
    float movedFor_ = 0;  // 最後の Draw から Update がゲームを進めた秒数 (GameDrawFrame::dt)
    ScriptRunner scriptRunner_;
    // シーンを裏で読む (SceneLoad.h)。最後に置く: 先に消える (裏のスレッドを止めて待ち、読みかけのシーンのスクリプトの
    // オブジェクトを DLL より先に消す)。
    SceneLoader loader_;
};

std::unique_ptr<game::Game> CreateGame(game::Host& host) { return std::make_unique<GameFromProject>(host); }

// 書き出したゲームがゲーム制作について登録するもの (生成された main が、下の C の名前で呼ぶ):
// ゲーム自身 (枠の game/Player.h) はソフトを知らない。エディターにはこれはない。
void RegisterForGame(RuntimeRegistry& registry) {
    RegisterRuntime(registry);  // (エディターと同じ部品: セーブする ...)
    static const game::GameInfo kGame{&CreateGame};
    registry.Contribute(game::kGamePoint, kGame);
}

}  // namespace

}  // namespace rm::game_production

RM_RUNTIME_ENTRY(rm_engine, game_production, rm::game_production::RegisterForGame)

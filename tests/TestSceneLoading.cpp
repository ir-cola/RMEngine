// シーンを裏で読む・重ねて読む・切り替えても残す (docs/SCENE_LOADING.md) のテスト: 残す物を移す (id はそのまま・ぶつかる
// 新しいシーンの物を付け替える・参照・親が残さない物なら一番上へ・部品のオブジェクトは同じ)、重ねて読むシーンの id の付け替え、
// 進み具合 (0..1・戻らない)、裏のスレッドで読む間は幕が真ん中で待つ・のぞく系は始まらない・カットは今のシーンが続く、
// 読み込み中のシーン、読めなかったとき、重ねて読む / 外すの記録、スクリプトの表 版 3。

#include "Test.h"

#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/SceneLoad.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Transition.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

// エンティティの参照 (EntityRef) を持つ部品の代わり: ゲームの設定の「最初のカメラ」。
GameSettings* RefHolder(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<GameSettings>());
    SceneEntity* e = s.Find(id);
    Component* c = e ? e->FindComponent(reflect::TypeOf<GameSettings>().name) : nullptr;
    return c && c->Known() ? static_cast<GameSettings*>(c->value.Get()) : nullptr;
}

const GameSettings* RefOf(const Scene& s, int id) {
    const SceneEntity* e = s.Find(id);
    const Component* c = e ? e->FindComponent(reflect::TypeOf<GameSettings>().name) : nullptr;
    return c && c->Known() ? static_cast<const GameSettings*>(c->value.Get()) : nullptr;
}

// 名前で (テストのシーンは名前が重ならない)。
int IdNamed(const Scene& s, std::string_view name) {
    for (const SceneEntity& e : s.Entities()) {
        if (e.data.name == name) return e.data.id;
    }
    return 0;
}

// 裏で読むテストのホスト: シーンの番号ごとの中身 (Scene::Save の形)。gate が閉じている番号は、開くまで裏のスレッドが待つ。
struct FakeScenes {
    std::unordered_map<size_t, json::Value> docs;
    std::unordered_map<size_t, std::atomic<bool>*> gates;
    std::atomic<int> reads{0};

    SceneLoadHost Host() {
        SceneLoadHost h;
        h.read = [this](size_t index, std::string* error, std::vector<std::string>&) -> std::optional<json::Value> {
            if (const auto g = gates.find(index); g != gates.end()) {
                for (int i = 0; i < 5000 && !g->second->load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            ++reads;
            const auto it = docs.find(index);
            if (it == docs.end()) {
                if (error) *error = "無いシーン";
                return std::nullopt;
            }
            return it->second;
        };
        h.build = [](size_t, const json::Value& doc, Scene& into, std::string*) {
            into.Load(doc);
            return true;
        };
        return h;
    }
};

json::Value OneEntityScene(const char* name) {
    Scene s;
    s.Create(name);
    return s.Save();
}

// SwitchAskedScene を 1 フレーム (ホストがするように: 準備をしてから)。
SceneSwitch Step(Scene& playing, ScriptWorld& w, SceneLoader& loader, float dt = 0.1f) {
    ScriptModule m;
    ScriptRunner r;
    const std::vector<ScriptOrderEntry> order;
    std::string err;
    w.unscaledDt = dt;
    loader.Prepare({});
    return SwitchAskedScene(playing, w, r, m, order, {}, &err);
}

// 裏のスレッドが読み終わるまで (多くても 5 秒) フレームを回す。
SceneSwitch StepUntil(Scene& playing, ScriptWorld& w, SceneLoader& loader, SceneSwitch want, int* frames = nullptr) {
    for (int i = 0; i < 5000; ++i) {
        const SceneSwitch s = Step(playing, w, loader, 0.01f);
        if (frames) ++*frames;
        if (s == want) return s;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return SceneSwitch::None;
}

SceneTransition Make(TransitionKind kind, float seconds) {
    SceneTransition t;
    t.kind = kind;
    t.seconds = seconds;
    return t;
}

}  // namespace

// 残す物を移す: id はそのまま・その下の物ごと・部品のオブジェクトは同じ場所 (スクリプトは動き続けられる)。新しいシーンの
// ぶつかる物の id を付け替え (親と参照も)、前のシーンの残さない物を指す参照は消す。親が残さない物なら一番上へ。
RM_TEST(SceneLoading_MoveKeptKeepsIdsAndRemaps) {
    Scene from;
    const int a = from.Create("A");      // 1: 残す
    const int b = from.Create("B", a);   // 2: A の下
    const int c = from.Create("C");      // 3: 残さない
    const int d = from.Create("D", c);   // 4: 残す (親は残さない)
    from.Find(a)->data.keep = true;
    from.Find(d)->data.keep = true;
    GameSettings* ra = RefHolder(from, a);
    CHECK(ra != nullptr);
    ra->startCamera.id = static_cast<uint64_t>(c);  // 残さない物を指す: 消える
    GameSettings* rb = RefHolder(from, b);
    rb->startCamera.id = static_cast<uint64_t>(a);  // 残す物を指す: そのまま
    const void* dataOfA = from.Find(a)->components[0].value.Get();
    CHECK(IsKept(from, b) && IsKept(from, a) && !IsKept(from, c) && IsKept(from, d));

    Scene into;
    const int x = into.Create("X");      // 1: A とぶつかる
    const int y = into.Create("Y", x);   // 2: B とぶつかる
    into.Create("Z");                    // 3: ぶつからない (C は移らない)
    GameSettings* rz = RefHolder(into, 3);
    rz->startCamera.id = static_cast<uint64_t>(x);  // 付け替えた X を指す

    const KeptMove moved = MoveKept(from, into);
    CHECK(moved.ids.size() == 3 && moved.lifted == 1);
    CHECK(from.Entities().size() == 1 && from.Find(c) && !from.Find(a) && !from.Find(d));
    // 残す物の id はそのまま。
    CHECK(into.Find(a) && into.Find(a)->data.name == "A" && into.Find(b)->data.parent == a);
    CHECK(into.Find(d) && into.Find(d)->data.name == "D" && into.Find(d)->data.parent == 0);  // (一番上へ)
    CHECK(into.Find(a)->components[0].value.Get() == dataOfA);
    CHECK(RefOf(into, a)->startCamera.id == 0 && RefOf(into, b)->startCamera.id == static_cast<uint64_t>(a));
    // 新しいシーンの X と Y は付け替わった (親と参照も)。
    const int nx = IdNamed(into, "X"), ny = IdNamed(into, "Y");
    CHECK(nx != x && ny != y && nx > d && ny > d && moved.remapped.at(x) == nx && moved.remapped.at(y) == ny);
    CHECK(into.Find(ny)->data.parent == nx && RefOf(into, IdNamed(into, "Z"))->startCamera.id == static_cast<uint64_t>(nx));
    CHECK(into.NextId() > std::max(nx, ny) && into.Entities().size() == 6);
    // 残す物が無ければ何もしない。
    Scene none, other;
    other.Create("W");
    CHECK(MoveKept(none, other).ids.empty() && other.Entities().size() == 1);
    // 「残す」は保存される (エンティティの欄)。
    Scene again;
    again.Load(into.Save());
    CHECK(again.Find(a)->data.keep && !again.Find(nx)->data.keep);
}

// 重ねて読むシーン: 全部の物が足す先の NextId からの新しい id (親・参照も付け替え、外を指す参照は消す)。いつも読むシーンは
// 一番上の物に「残す」が付く。
RM_TEST(SceneLoading_MergeRenumbers) {
    Scene into;
    for (int i = 0; i < 4; ++i) into.Create("既存");
    const int first = into.NextId();
    Scene added;
    const int p = added.Create("親");
    const int q = added.Create("子", p);
    GameSettings* rq = RefHolder(added, q);
    rq->startCamera.id = static_cast<uint64_t>(p);
    GameSettings* rp = RefHolder(added, p);
    rp->startCamera.id = 999;  // (このシーンに無い物)
    const std::vector<int> ids = MergeScene(into, std::move(added), true);
    CHECK(ids.size() == 2 && ids[0] >= first && ids[1] >= first);
    const int np = IdNamed(into, "親"), nq = IdNamed(into, "子");
    CHECK(np >= first && nq >= first && into.Find(nq)->data.parent == np);
    CHECK(RefOf(into, nq)->startCamera.id == static_cast<uint64_t>(np) && RefOf(into, np)->startCamera.id == 0);
    CHECK(into.Find(np)->data.keep && !into.Find(nq)->data.keep && IsKept(into, nq));
    CHECK(into.Entities().size() == 6 && into.NextId() > std::max(np, nq));
}

// 進み具合: 0..1、読む物が増えても戻らない、読み終わったときだけ 1。
RM_TEST(SceneLoading_ProgressIsMonotonic) {
    LoadCounts c;
    float shown = LoadFraction(c, 0);
    CHECK(shown >= 0 && shown < 0.01f);
    c.read = 1;
    c.toRead = 2;
    const float half = LoadFraction(c, shown);
    CHECK(half > shown && half < 1);
    c.toRead = 10;  // (先のファイルが分かった: 割合は下がるが、見せる値は戻らない)
    CHECK(LoadFraction(c, half) == half);
    c.read = 10;
    c.built = true;
    c.toPrepare = 4;
    c.prepared = 2;
    const float most = LoadFraction(c, half);
    CHECK(most > half && most < 1);
    c.prepared = 4;
    CHECK(LoadFraction(c, most) < 1);  // (準備し終わっても、切り替えられるまでは 1 にしない)
    c.ready = true;
    CHECK(LoadFraction(c, most) == 1);
    CHECK(LoadFraction(LoadCounts{}, 2.f) == 1 && LoadFraction(LoadCounts{}, -1.f) >= 0);
    // シーンの JSON が指すアセットの id (重ねない・入れ子の中も)。
    json::Value doc = json::Value::MakeObject();
    json::Value list = json::Value::MakeArray();
    list.Push(json::Value("0123456789abcdef0123456789abcdef"));
    list.Push(json::Value("0123456789abcdef0123456789abcdef"));
    list.Push(json::Value("not-a-guid"));
    json::Value inner = json::Value::MakeObject();
    inner.Set("model", "fedcba9876543210fedcba9876543210");
    list.Push(inner);
    doc.Set("entities", list);
    CHECK((AssetIdsInDoc(doc) == std::vector<std::string>{"0123456789abcdef0123456789abcdef", "fedcba9876543210fedcba9876543210"}));
}

// 幕の演出: 真ん中に来ても裏で読み終わっていなければ、幕を閉じたまま待つ (毎フレーム真ん中)。読み終わったら切り替えて開く。
RM_TEST(SceneLoading_CurtainHoldsUntilLoaded) {
    FakeScenes fake;
    std::atomic<bool> gate{false};
    fake.docs[1] = OneEntityScene("ステージ");
    fake.gates[1] = &gate;
    SceneLoader loader;
    loader.SetHost(fake.Host());
    ScriptWorld w;
    w.loader = &loader;
    w.sceneNames = {"Title", "Stage"};
    w.sceneIndex = 0;
    Scene playing;
    playing.Create("タイトル");
    const SceneTransition fade = Make(TransitionKind::Fade, 0.4f);
    CHECK(AskScene(w, 1, &fade) && w.transition.phase == TransitionPhase::Run);
    for (int i = 0; i < 20; ++i) CHECK(Step(playing, w, loader) == SceneSwitch::None);
    CHECK(LookOf(w.transition).cover > 0.999f && LookOf(w.transition).closing && w.sceneIndex == 0);  // (閉じきって待つ)
    CHECK(LoadingSceneIndex(w) == 1 && SceneLoadProgress(w) < 1 && SceneBusy(w));
    gate = true;
    CHECK(StepUntil(playing, w, loader, SceneSwitch::Switched) == SceneSwitch::Switched);
    CHECK(w.sceneIndex == 1 && IdNamed(playing, "ステージ") != 0 && !LookOf(w.transition).closing);
    CHECK(LoadingSceneIndex(w) == -1 && SceneLoadProgress(w) == 1 && fake.reads == 1);
    for (int i = 0; i < 10; ++i) Step(playing, w, loader);
    CHECK(!SceneBusy(w));
    // 先に読んでおいたシーン: 後の頼みはすぐ (カットはそのフレームの後で) 切り替わる。
    fake.docs[0] = OneEntityScene("タイトル2");
    loader.Request(0);
    for (int i = 0; i < 5000 && loader.Status(0) == SceneReady::Waiting; ++i) {
        loader.Pump();
        loader.Prepare({});
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(loader.Status(0) == SceneReady::Ready);
    CHECK(AskScene(w, 0, nullptr) && Step(playing, w, loader) == SceneSwitch::Switched && w.sceneIndex == 0);
}

// のぞく系は読み終わるまで始まらない (前の画面を写さない・何も描かない)。カットは読み終わるまで今のシーンが動き続ける。
RM_TEST(SceneLoading_RevealWaitsAndCutKeepsRunning) {
    FakeScenes fake;
    std::atomic<bool> gate{false};
    fake.docs[1] = OneEntityScene("ステージ");
    fake.gates[1] = &gate;
    SceneLoader loader;
    loader.SetHost(fake.Host());
    ScriptWorld w;
    w.loader = &loader;
    w.sceneNames = {"Title", "Stage"};
    w.sceneIndex = 0;
    Scene playing;
    playing.Create("タイトル");
    const SceneTransition cross = Make(TransitionKind::CrossFade, 0.3f);
    CHECK(AskScene(w, 1, &cross) && w.transition.phase == TransitionPhase::Wait);
    for (int i = 0; i < 10; ++i) {
        CHECK(Step(playing, w, loader) == SceneSwitch::None);
        CHECK(!LookOf(w.transition).visible && !LookOf(w.transition).capture);
    }
    gate = true;
    // 読み終わった: 写す (Capture) → 次のフレームで切り替える。
    bool captured = false;
    for (int i = 0; i < 5000 && w.sceneIndex == 0; ++i) {
        captured = captured || LookOf(w.transition).capture;
        if (Step(playing, w, loader, 0.01f) == SceneSwitch::Switched) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(w.sceneIndex == 1 && captured && LookOf(w.transition).snapshot);
    for (int i = 0; i < 10; ++i) Step(playing, w, loader);
    CHECK(!w.transition.Active());

    // カット: 頼みは残り、今のシーンが動き続ける。
    std::atomic<bool> gate0{false};
    fake.docs[0] = OneEntityScene("タイトル");
    fake.gates[0] = &gate0;
    CHECK(AskScene(w, 0, nullptr) && !w.transition.Active());
    for (int i = 0; i < 5; ++i) CHECK(Step(playing, w, loader) == SceneSwitch::None);
    CHECK(w.sceneIndex == 1 && w.sceneAsked == 0 && SceneBusy(w));
    gate0 = true;
    CHECK(StepUntil(playing, w, loader, SceneSwitch::Switched) == SceneSwitch::Switched && w.sceneIndex == 0);
}

// 読み込み中のシーン: 幕が閉じても読み終わっていないときだけ、その下でそれに切り替えて幕を開ける。読み終わったら同じ演出で
// もう一度閉じて切り替える。読めなかったシーンは今のシーンのまま (幕は開ける)。
RM_TEST(SceneLoading_LoadingSceneAndFailure) {
    FakeScenes fake;
    std::atomic<bool> gate{false};
    fake.docs[1] = OneEntityScene("ステージ");
    fake.docs[2] = OneEntityScene("Now Loading");
    fake.gates[1] = &gate;
    SceneLoader loader;
    loader.SetHost(fake.Host());
    ScriptWorld w;
    std::vector<std::string> errors;
    w.log = [&](int level, std::string_view t) {
        if (level == 2) errors.emplace_back(t);
    };
    w.loader = &loader;
    w.sceneNames = {"Title", "Stage", "Loading", "Missing"};
    w.sceneIndex = 0;
    w.loadingScene = 2;
    Scene playing;
    const int keeper = playing.Create("残す BGM");
    playing.Find(keeper)->data.keep = true;
    playing.Create("タイトル");
    const SceneTransition fade = Make(TransitionKind::Fade, 0.2f);
    CHECK(AskScene(w, 1, &fade));
    SceneSwitch s = SceneSwitch::None;
    for (int i = 0; i < 20 && s == SceneSwitch::None; ++i) s = Step(playing, w, loader);
    CHECK(s == SceneSwitch::Switched && w.sceneIndex == 2 && w.loadingFor == 1 && w.sceneAsked == 1);
    CHECK(IdNamed(playing, "Now Loading") != 0 && playing.Find(keeper) && w.switchedKept == std::vector<int>{keeper});  // (残す物も移る)
    CHECK(!LookOf(w.transition).closing);  // (幕を開ける)
    for (int i = 0; i < 10; ++i) CHECK(Step(playing, w, loader) == SceneSwitch::None);
    CHECK(!w.transition.Active() && w.sceneIndex == 2 && LoadingSceneIndex(w) == 1);
    gate = true;
    // 読み終わった: 同じ演出でもう一度閉じ、真ん中で切り替える。
    CHECK(StepUntil(playing, w, loader, SceneSwitch::Switched) == SceneSwitch::Switched);
    CHECK(w.sceneIndex == 1 && w.loadingFor == -1 && IdNamed(playing, "ステージ") != 0 && playing.Find(keeper) && IdNamed(playing, "Now Loading") == 0);
    for (int i = 0; i < 10; ++i) Step(playing, w, loader);
    CHECK(!SceneBusy(w));

    // 読めないシーン: 今のシーンのまま、幕は開く (失敗を返す)。
    w.loadingScene = -1;  // (読むのが遅れても、読み込み中のシーンには行かない)
    CHECK(AskScene(w, 3, &fade));
    CHECK(StepUntil(playing, w, loader, SceneSwitch::Failed) == SceneSwitch::Failed);
    CHECK(w.sceneIndex == 1 && w.sceneAsked == -1 && !LookOf(w.transition).closing);
}

// 重ねて読む: 読み終わったフレームの後で足す (新しい id)。同じシーン・今のシーンは足せない。外すと、そこから来た物は消える
// (残す物は除く)。切り替えると足したシーンの記録も消える (いつも読むシーンは残る)。
RM_TEST(SceneLoading_AddAndRemoveScenes) {
    FakeScenes fake;
    {
        Scene ui;
        const int root = ui.Create("HUD");
        ui.Create("体力", root);
        const int kept = ui.Create("残す物", root);
        ui.Find(kept)->data.keep = true;
        fake.docs[1] = ui.Save();
    }
    fake.docs[2] = OneEntityScene("いつも");
    fake.docs[3] = OneEntityScene("次");
    SceneLoader loader;
    loader.SetHost(fake.Host());
    ScriptWorld w;
    int warnings = 0;
    w.log = [&](int level, std::string_view) { warnings += level == 1 ? 1 : 0; };
    w.loader = &loader;
    w.sceneNames = {"Field", "Hud", "Always", "Next"};
    w.sceneIndex = 0;
    w.alwaysScene = 2;
    Scene playing;
    playing.Create("地面");
    CHECK(StartAlwaysScene(playing, w) && SceneAdded(w, 2) && playing.Find(IdNamed(playing, "いつも"))->data.keep);
    CHECK(AddScene(w, 1) && !SceneAdded(w, 1));
    CHECK(!AddScene(w, 1) && !AddScene(w, 0) && warnings == 2);  // (2 度目・今のシーン)
    for (int i = 0; i < 5000 && !SceneAdded(w, 1); ++i) {
        Step(playing, w, loader);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(SceneAdded(w, 1) && IdNamed(playing, "HUD") != 0 && IdNamed(playing, "体力") != 0);
    const int hud = IdNamed(playing, "HUD"), kept = IdNamed(playing, "残す物");
    CHECK(playing.Find(IdNamed(playing, "体力"))->data.parent == hud && hud > 2);
    CHECK(!RemoveScene(playing, w, 2));  // (いつも読むシーンは外せない)
    CHECK(RemoveScene(playing, w, 1) && !SceneAdded(w, 1));
    CHECK(w.destroyAsked == std::vector<int>{hud} && playing.Find(kept)->data.parent == 0);  // (残す物は一番上へ出して残す)
    playing.Delete(w.destroyAsked);
    w.destroyAsked.clear();
    CHECK(IdNamed(playing, "HUD") == 0 && playing.Find(kept));
    // 世界のセーブに入れない物: 残す物と重ねたシーンの物。
    const std::vector<int> leaving = NotOfScene(playing, w);
    CHECK(std::find(leaving.begin(), leaving.end(), kept) != leaving.end() && std::find(leaving.begin(), leaving.end(), IdNamed(playing, "いつも")) != leaving.end());
    // 切り替え: 足したシーンの記録は消え、いつも読むシーンの物 (残す物) は移る。
    CHECK(AddScene(w, 1));
    CHECK(AskScene(w, 3, nullptr) && w.addAsked.empty());  // (重ねて読む途中の物は捨てる)
    CHECK(StepUntil(playing, w, loader, SceneSwitch::Switched) == SceneSwitch::Switched);
    CHECK(w.sceneIndex == 3 && SceneAdded(w, 2) && !SceneAdded(w, 1) && IdNamed(playing, "いつも") != 0 && IdNamed(playing, "次") != 0);
    CHECK(IdNamed(playing, "地面") == 0 && playing.Find(kept));
    ResetSceneLoading(w);
    CHECK(w.added.empty() && !loader.Busy());
}

// スクリプトの表 版 3: Keep / IsKept (保存しない印)・Preload・LoadProgress・AddScene の名前。古い版の表もそのまま。
RM_TEST(SceneLoading_ScriptApiVersion3) {
    FakeScenes fake;
    fake.docs[1] = OneEntityScene("ステージ");
    SceneLoader loader;
    loader.SetHost(fake.Host());
    ScriptWorld w;
    w.sceneNames = {"Title", "Stage"};
    w.sceneIndex = 0;
    Scene playing;
    const int e = playing.Create("プレイヤー");
    const int child = playing.Create("剣", e);
    w.scene = &playing;
    const RmApi api = MakeScriptApi(w);
    const auto* g3 = static_cast<const RmGameApi3*>(api.part(api.ctx, RM_PART_GAME, RM_PART_GAME_VERSION3));
    CHECK(g3 != nullptr && api.part(api.ctx, RM_PART_GAME, RM_PART_GAME_VERSION2) != nullptr);
    CHECK(g3->isKept(api.ctx, static_cast<RmEntityId>(child)) == 0);
    CHECK(g3->keep(api.ctx, static_cast<RmEntityId>(e), 1) == 1 && g3->isKept(api.ctx, static_cast<RmEntityId>(child)) == 1);
    CHECK(g3->keep(api.ctx, 9999, 1) == 0);
    CHECK(g3->keep(api.ctx, static_cast<RmEntityId>(e), 0) == 1 && g3->isKept(api.ctx, static_cast<RmEntityId>(e)) == 0);
    // ローダーが無い (古いホスト・テスト): 先に読めない・重ねられない。進み具合は 1。
    CHECK(g3->preload(api.ctx, "Stage") == 0 && g3->addScene(api.ctx, "Stage") == 0 && g3->loadProgress(api.ctx) == 1 && g3->loading(api.ctx) == 0);
    w.loader = &loader;
    CHECK(g3->preload(api.ctx, "Stage") == 1 && g3->preload(api.ctx, "Nothing") == 0);
    CHECK(g3->loading(api.ctx) == 1);
    char name[16]{};
    CHECK(g3->loadingScene(api.ctx, name, sizeof(name)) == 5 && std::string(name) == "Stage");
    CHECK(g3->sceneAdded(api.ctx, "Stage") == 0 && g3->removeScene(api.ctx, "Stage") == 0);
    loader.Clear();
}

// 演出の待ち (のぞく系): Wait の間は進まず何も描かない。StartAfterWait で写すところから。幕の系は待たない。
RM_TEST(SceneLoading_TransitionWaitPhase) {
    TransitionRun run;
    BeginTransition(run, Make(TransitionKind::Slide, 0.5f), 1);
    WaitBeforeStart(run);
    CHECK(run.phase == TransitionPhase::Wait && run.Active() && !StepTransition(run, 1.0f) && !LookOf(run).visible);
    StartAfterWait(run);
    CHECK(run.phase == TransitionPhase::Capture && LookOf(run).capture);
    CHECK(!StepTransition(run, 0.1f) && StepTransition(run, 0.1f));  // (写すフレーム → 切り替える)
    TransitionRun curtain;
    BeginTransition(curtain, Make(TransitionKind::Fade, 0.5f), 1);
    WaitBeforeStart(curtain);
    CHECK(curtain.phase == TransitionPhase::Run);
}

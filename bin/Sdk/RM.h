// RM.h - ゲームの動きを C++ で書く (RM Engine のスクリプト)。
//
// ■ スクリプト
//
//   // Assets/Scripts/Mover.h
//   #pragma once
//   #include "RM.h"
//
//   RM_SCRIPT(Label="動く")
//   struct Mover {
//       RM_PROPERTY(Edit, Label="速さ", Min=0) float speed = 3.0f;   // インスペクターに出て、保存される
//       RM_TRANSIENT()                          float time = 0;       // 出さず、保存もしない
//
//       void BeginPlay(rm::Entity self);           // ゲームが始まるとき (またはエンティティができたとき)
//       void Tick(rm::Entity self, float dt);      // 毎フレーム。dt = 前のフレームからの秒数
//       void EndPlay(rm::Entity self);             // ゲームが止まるとき (または壊した / 外したとき)
//       void OnReloaded(rm::Entity self);          // Play 中にスクリプトを作り直した
//       // 物理 (RMPhysics.h: エンティティの Collider) と一緒に - フレームの固定の刻みの後:
//       void OnHit(rm::Entity self, rm::Entity other);           // `other` に触れ始めた (離れるまで 1 回)
//       void OnTriggerEnter(rm::Entity self, rm::Entity other);  // `other` がトリガーに入った (またはこちらが入った)
//       void OnTriggerExit(rm::Entity self, rm::Entity other);   // ... そして出た
//       void OnCollisionExit(rm::Entity self, rm::Entity other); // `other` から離れた (OnHit の対)
//       void OnFixedUpdate(rm::Entity self, float dt);           // 固定の刻みごと、物理が進む直前に (dt = 刻みの秒数。
//                                                                // 1 フレームに 0 回以上。力を毎刻み同じだけかけるならここで)
//       // ゲーム UI (RMUI.h: エンティティの ボタン) と一緒に - フレームのシステムの後:
//       void OnClick(rm::Entity self);                           // ボタンが押された (マウス / 決定)
//       // rm::Events (下) - フレームの Tick の後:
//       void OnEvent(rm::Entity self, const rm::Event& e);       // 送られたイベント (またはすべてのエンティティへ)
//   };
//
// ■ ほかにあるもの (それぞれ、さらに下の書いてある所で説明する)
//   rm::Find / FindWithTag / FindAllWithTag、Entity::Tag / Layer / SetParent / Children / FindChild
//   rm::Input (アクション。プレイヤー 0..3 ごと。プレイヤー自身の割り当て)、rm::Mouse、rm::Key、rm::Pad
//   rm::DeltaTime / Time / TimeScale / SetTimeScale / UnscaledDeltaTime / FrameCount
//   rm::HitStop (当てた物と当たった物だけを一瞬止める) / SetLocalTimeScale (物ごとの時間の速さ)
//   rm::Task + rm::StartCoroutine (co_await rm::WaitSeconds ...)、rm::After / rm::Every (タイマー)
//   rm::Events::Send / SendTo / SendDown、rm::Game (シーン、Quit)、Global:: (グローバル変数)、rm::Save
//   rm::Object::SetColor (3D の物も 2D の物も)、rm::Debug::ScreenText (画面に文字。物の上は RM3D.h / RM2D.h の Debug::Text)
//   rm::Replay (リプレイの再生中か)、rm::Ghost (タイムアタックの前の走り)、rm::Checkpoint (やられたら最後に通った所へ)
//   rm::Photo (フォトモード: 時間を止めて自由なカメラで撮る)
//   rm::Data / rm::DataRef<T> (データのアセット .rmdata: スクリプトの RM_STRUCT の値をアセットに)
//   RMMath.h (ここに含まれる): Vec2 / Vec3 の + - *、Length、Normalize、Lerp、rm::Math、rm::Quat、rm::Random
//
//   // Assets/Scripts/Mover.cpp
//   #include "Mover.h"
//   #include "RM3D.h"                              // 3D の Transform (RM2D.h: 2D)
//   void Mover::Tick(rm::Entity self, float dt) {
//       rm::Vec3 p = rm::Transform3D(self).Position();
//       p.x += rm::Input::Axis("MoveX") * speed * dt;   // ゲーム設定の 入力 のアクション
//       rm::Transform3D(self).SetPosition(p);
//   }
//
// ■ ルール
//   * スクリプトはただの構造体 (コンストラクターなし、基底クラスなし、private なし)。メンバーは
//     すべて RM_PROPERTY(...) か RM_TRANSIENT() にする。欄の型: bool、int、float、std::string、rm::Vec2、
//     rm::Vec3、rm::Color、rm::EntityRef、rm::PrefabRef / rm::ImageRef / rm::ModelRef / rm::SoundRef / rm::DialogRef / rm::TimelineRef (アセット)、
//     rm::DataRef<T> (データのアセット。T はスクリプトの RM_STRUCT)、
//     RM_ENUM の enum class、RM_STRUCT の構造体 (そのメンバーも RM_PROPERTY)、
//     そしてそれらの std::vector (vector の vector は不可)。
//
//       RM_ENUM() enum class Mode { RM_ITEM(Label="歩く") Walk, Run };
//       RM_STRUCT() struct Wave { RM_PROPERTY(Edit) int count = 3; RM_PROPERTY(Edit) float gap = 1; };
//       RM_SCRIPT() struct Spawner {
//           RM_PROPERTY(Edit) rm::PrefabRef enemy;            // インスペクターで .rmprefab を選ぶ
//           RM_PROPERTY(Edit) std::vector<Wave> waves;
//           RM_PROPERTY(Edit) Mode mode = Mode::Walk;
//       };
//   * RM_PROPERTY: Edit (表示する)、ReadOnly、Label="..."、Tooltip="..."、Min=、Max=、Step=。
//   * フックは省略できる: 要るものだけ書く。状態を `static` 変数に持たないこと。スクリプトを
//     作り直すと捨てられる (欄は名前で値を引き継ぐ)。
//   * 複数のスクリプトは型ごとに動く: 型の順はゲーム設定の スクリプトの実行順 (小さいほうが先。
//     載っていない型は 0、そのあと名前順)。同じ型の中は、エンティティごと、付けた順。フレーム中に
//     作られたものは、最初の Tick の前に BeginPlay を受ける。
//   * 落ちたスクリプト (null ポインターなど) は、それだけが止まり、コンソールに知らせる。
//     エディターとほかのスクリプトは動き続ける。
//   * 作る・壊す: rm::Spawn("Bullet") / rm::Spawn(enemyPrefab) はエンティティをすぐ作る (すぐ
//     設定すること)。そのスクリプトは次のフレームで始まる。self.Destroy() と Remove<T>() は
//     フレームの終わりに効く (先に EndPlay。子も一緒に消える)。壊されたものの Entity は
//     もう Valid() ではない。それに対する呼び出しは何もしない。
//   * 自分のヘッダーには、生成されたものを何も include しない: rmgen がそれを読んで、登録を書く。
//
// エンジンが渡すヘッダーはこれだけ: RM.h (これ)、RmAbi.h (境界。C)、プラグインの部品
// (RM3D.h、RM2D.h)。Visual Studio で名前にカーソルを乗せると、何をするかが読める。
#pragma once

#include "RmAbi.h"

#include <coroutine>
#include <cstdint>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>  // (欄は std::vector でもよい)

// --- アノテーション (rmgen が読む。展開すると何も残らない) ---------------------------------
#ifndef RM_SCRIPT
#define RM_SCRIPT(...)
#endif
#ifndef RM_PROPERTY
#define RM_PROPERTY(...)
#endif
#ifndef RM_TRANSIENT
#define RM_TRANSIENT(...)
#endif
#ifndef RM_STRUCT
#define RM_STRUCT(...)
#endif
#ifndef RM_ENUM
#define RM_ENUM(...)
#endif
#ifndef RM_ITEM
#define RM_ITEM(...)
#endif

namespace rm {

// エンジンの表 (DLL を読み込んだときに設定する。rmgen が登録に書く)。
const RmApi* Api();

struct Vec2 {
    float x = 0, y = 0;
    bool operator==(const Vec2&) const = default;
};
struct Vec3 {
    float x = 0, y = 0, z = 0;
    bool operator==(const Vec3&) const = default;
};
struct Color {
    float r = 1, g = 1, b = 1, a = 1;
    bool operator==(const Color&) const = default;
};

}  // namespace rm

#define RM_RANDOM_FROM_ENGINE 1  // (rm::Random の流れはエンジンのもの: 下の Random::detail::EngineNext)
#include "RMMath.h"  // Vec2 / Vec3 の + - *、Length、Normalize、Lerp、rm::Math、rm::Quat、rm::Random

namespace rm {
// インスペクターで選んだエンティティ (階層からドラッグする)。使うときは Entity(ref)。
struct EntityRef {
    uint64_t id = 0;
};

// インスペクターで選んだアセット (アセット パネルからドラッグする)。id で持つので、ファイルを
// 動かしても名前を変えても保たれる。ただのバイト列 (エンジンが読み書きする): 自由にコピーしてよい。
struct PrefabRef {  // .rmprefab: rm::Spawn(ref)
    char guid[RM_ASSET_ID_SIZE] = {};
    bool Empty() const { return guid[0] == 0; }
};
struct ImageRef {  // 画像
    char guid[RM_ASSET_ID_SIZE] = {};
    bool Empty() const { return guid[0] == 0; }
};
struct ModelRef {  // 3D のモデル
    char guid[RM_ASSET_ID_SIZE] = {};
    bool Empty() const { return guid[0] == 0; }
};
struct SoundRef {  // 音 (WAV / OGG ...): rm::Audio::Play(ref) - RMAudio.h
    char guid[RM_ASSET_ID_SIZE] = {};
    bool Empty() const { return guid[0] == 0; }
};
struct DialogRef {  // 会話 (.rmdialog): rm::Dialog::Start(ref) - RMDialog.h
    char guid[RM_ASSET_ID_SIZE] = {};
    bool Empty() const { return guid[0] == 0; }
};
struct TimelineRef {  // タイムライン (.rmtimeline): rm::Timeline::Play(director, ref) - RMTimeline.h
    char guid[RM_ASSET_ID_SIZE] = {};
    bool Empty() const { return guid[0] == 0; }
};
// データのアセット (.rmdata: スクリプトの RM_STRUCT の値。アセットのパネルの「作成 ▸ データ」で作る)。T はその型。
//   RM_PROPERTY(Edit) rm::DataRef<Item> weapon;   →   const Item* it = weapon.Get();
template <class T>
struct DataRef {
    char guid[RM_ASSET_ID_SIZE] = {};
    bool Empty() const { return guid[0] == 0; }
    const T* Get() const;  // (下の rm::Data で定義する)。null: 空・無い・型が違う
};

struct Entity;
// API の部品を名前で (下で定義する)。
template <class T>
const T* Part(const char* name, uint32_t version);
namespace detail {
// エンジンの部品のハンドル (RM3D.h の Transform3D ...): その型の名前を持ち、Entity から作る。
template <class T>
concept EngineComponent = requires { T::kComponentType; };
template <class T>
std::string TypeName();
template <class T>
const char* ComponentName() {
    if constexpr (EngineComponent<T>) {
        return T::kComponentType;
    } else {
        static const std::string name = TypeName<T>();
        return name.c_str();
    }
}
template <class T>
std::string TypeName() {
    // T の C++ の名前。エンジンが保存するもの ("Mover"、"game::Mover")。
    std::string_view s = __FUNCSIG__;
    const size_t b = s.find("TypeName<") + 9;
    const size_t e = s.rfind(">(void)");
    std::string t(s.substr(b, e - b));
    for (std::string_view p : {"struct ", "class "}) {
        if (t.rfind(p, 0) == 0) t.erase(0, p.size());
    }
    // プラグインのテンプレートのスクリプト (エンジンに一緒にコンパイルしたもの) は、名前空間 rm を
    // rm_tpl__<作者>__<名前> に置き換えてある (rmgen --builtin): 保存する名前は rm:: のまま。
    if (t.rfind("rm_tpl__", 0) == 0) {
        if (const size_t c = t.find("::"); c != std::string::npos) t.replace(0, c, "rm");
    }
    return t;
}
}  // namespace detail

// シーンのエンティティ (その id で)。コピーが軽い。見つけたものを使う前に Valid() を確かめる。
struct Entity {
    RmEntityId id = 0;

    Entity() = default;
    explicit Entity(RmEntityId i) : id(i) {}
    Entity(EntityRef r) : id(r.id) {}

    // そのエンティティがある (消されていない)。
    bool Valid() const { return id != 0 && Api()->core->exists(Api()->ctx, id) != 0; }
    // 有効: そのエンティティも親もすべてオンになっている。
    bool Active() const { return Api()->core->isActive(Api()->ctx, id) != 0; }
    void SetActive(bool on) const { Api()->core->setActive(Api()->ctx, id, on ? 1 : 0); }
    std::string Name() const {
        char buf[256];
        const uint32_t n = Api()->core->getName(Api()->ctx, id, buf, sizeof(buf));
        if (n < sizeof(buf)) return std::string(buf, n);
        std::string s(n + 1, '\0');
        Api()->core->getName(Api()->ctx, id, s.data(), n + 1);
        s.resize(n);
        return s;
    }
    Entity Parent() const { return Entity(Api()->core->parent(Api()->ctx, id)); }
    void SetName(std::string_view name) const;

    // 親が変わる: `parent` の下 (無効な Entity: 一番上)、子の最後に。keepWorld: ワールドでの場所は
    // そのまま (新しい親の分を補うように Transform を変える)。false: Transform はそのまま (新しい親と
    // 一緒に動く)。False が返ったら断られた (自分自身の下には入れない)。
    bool SetParent(Entity parent, bool keepWorld = true) const;
    // その子。階層の順 (無効な Entity: 一番上のエンティティ)。
    std::vector<Entity> Children() const;
    // この名前の最初の子 (または "Arm/Hand" のように、もっと深く)。無ければ無効。
    Entity FindChild(std::string_view path) const;

    // タグとレイヤー (名前。ゲーム設定の タグ / レイヤー に並ぶ)。"" = なし / 既定のレイヤー。
    std::string Tag() const;
    void SetTag(std::string_view tag) const;
    bool CompareTag(std::string_view tag) const { return Tag() == tag; }
    std::string Layer() const;
    void SetLayer(std::string_view layer) const;

    // このフレームの終わりに、その下のものと一緒に消える (先に EndPlay)。
    void Destroy() const { Api()->core->destroy(Api()->ctx, id); }

    // 部品。T がスクリプト (Add / Get は T* を返す。無ければ null) か、RM3D.h / RM2D.h にあるエンジンの
    // 部品 (rm::Transform3D、rm::Transform2D: それ自体を返す。あれば Valid())。
    //   auto* hp = self.Add<Health>();          hp->max = 10;     // スクリプト: BeginPlay は次のフレーム
    //   self.Add<rm::Transform3D>().SetPosition({0, 1, 0});
    //   if (auto* h = other.Get<Health>()) h->hp -= 1;
    //   self.Remove<Health>();                                    // フレームの終わりに (EndPlay)
    template <class T>
    auto Add() const {
        void* p = Api()->core->addComponent(Api()->ctx, id, detail::ComponentName<T>());
        if constexpr (detail::EngineComponent<T>) {
            (void)p;
            return T(*this);
        } else {
            return static_cast<T*>(p);
        }
    }
    template <class T>
    auto Get(uint32_t nth = 0) const {
        if constexpr (detail::EngineComponent<T>) {
            return T(*this);
        } else {
            return static_cast<T*>(Api()->core->getScript(Api()->ctx, id, detail::ComponentName<T>(), nth));
        }
    }
    template <class T>
    bool Remove(uint32_t nth = 0) const {
        return Api()->core->removeComponent(Api()->ctx, id, detail::ComponentName<T>(), nth) != 0;
    }
    template <class T>
    uint32_t Count() const {
        return Api()->core->countComponents(Api()->ctx, id, detail::ComponentName<T>());
    }
    // (スクリプト用の Get の古い名前)
    template <class T>
    T* GetScript(uint32_t nth = 0) const {
        return static_cast<T*>(Api()->core->getScript(Api()->ctx, id, detail::ComponentName<T>(), nth));
    }
    bool operator==(const Entity&) const = default;
};

// `name` という名前の新しいエンティティ (`parent` の下。none: 一番上)。空なので、要るものを足す。
// すぐに存在する。そのスクリプトは次のフレームで始まる。
inline Entity Spawn(std::string_view name, Entity parent = Entity()) {
    const std::string n(name);
    return Entity(Api()->core->spawn(Api()->ctx, n.c_str(), parent.id));
}
// Prefab のコピー (その中に入れ子になったものも)。欄が空か、ファイルが無ければ無効。
inline Entity Spawn(const PrefabRef& prefab, Entity parent = Entity()) {
    if (prefab.Empty()) return Entity();
    return Entity(Api()->core->spawnPrefab(Api()->ctx, prefab.guid, parent.id));
}

// この名前の最初のエンティティ (階層の順)。無ければ無効な Entity。
inline Entity Find(std::string_view name) {
    const std::string n(name);
    return Entity(Api()->core->findByName(Api()->ctx, n.c_str()));
}

// エディターのコンソール (とゲームのログ) へのメッセージ。
namespace Log {
inline void Info(std::string_view text) {
    const std::string t(text);
    Api()->core->log(Api()->ctx, 0, t.c_str());
}
inline void Warn(std::string_view text) {
    const std::string t(text);
    Api()->core->log(Api()->ctx, 1, t.c_str());
}
inline void Error(std::string_view text) {
    const std::string t(text);
    Api()->core->log(Api()->ctx, 2, t.c_str());
}
}  // namespace Log

// このフレームの秒数 (Tick の dt と同じ) と、ゲームが始まってからの秒数。
inline float DeltaTime() { return Api()->core->deltaTime(Api()->ctx); }
inline double Time() { return Api()->core->time(Api()->ctx); }

// キー (Windows の仮想キーコード: どの VK_ の値でも使える)。
namespace Key {
enum : int {
    Backspace = 0x08, Tab = 0x09, Enter = 0x0D, Shift = 0x10, Ctrl = 0x11, Alt = 0x12, Escape = 0x1B, Space = 0x20,
    Left = 0x25, Up = 0x26, Right = 0x27, Down = 0x28,
    D0 = '0', D1, D2, D3, D4, D5, D6, D7, D8, D9,
    A = 'A', B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    F1 = 0x70, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    MouseLeft = 0x01, MouseRight = 0x02, MouseMiddle = 0x04, MouseBack = 0x05, MouseForward = 0x06,
};
}  // namespace Key
// ゲームパッドの操作 (ゲーム設定の 入力 が呼ぶ名前で: Input::SetBinding 用)。
namespace Pad {
enum : int {
    // ボタンは場所の名前 (名前は Xbox のもの): A = 4 つのボタンの下 (PS ×・Switch B)、B = 右 (PS ○・Switch A)、
    // X = 左 (PS □・Switch Y)、Y = 上 (PS △・Switch X)。見せる名前は Input::ControlLabel。
    A = 0x100, B, X, Y, LB, RB, Back, Start, LeftThumb, RightThumb, Up, Down, Left, Right, LT, RT,
    LeftStickX, LeftStickY, RightStickX, RightStickY,
    // スティックの向きごと (0..1。ボタンのように使う)
    LeftStickUp, LeftStickDown, LeftStickLeft, LeftStickRight, RightStickUp, RightStickDown, RightStickLeft, RightStickRight,
};
// パッドの種類 (Input::PadKind)。
enum class Kind : int { None = 0, Xbox = 1, PlayStation = 2, Switch = 3, Other = 4 };
}  // namespace Pad

// API のうち、プラグインの部品 (RM3D.h が使う)。このエンジンにそのプラグインが無ければ null。
template <class T>
const T* Part(const char* name, uint32_t version) {
    return static_cast<const T*>(Api()->part(Api()->ctx, name, version));
}

// rm::Random (RMMath.h) の流れ: エンジンが 1 本持つ (種は Play の始めにエンジンが決め、リプレイが記録する)。
namespace Random::detail {
inline const RmRandomApi* EngineTable() {
    const RmApi* a = Api();
    return a ? static_cast<const RmRandomApi*>(a->part(a->ctx, RM_PART_RANDOM, RM_PART_RANDOM_VERSION)) : nullptr;
}
inline bool EngineNext(uint64_t& out) {
    const RmRandomApi* t = EngineTable();
    if (!t) return false;
    out = t->next(Api()->ctx);
    return true;
}
inline bool EngineSeed(uint64_t seed) {
    const RmRandomApi* t = EngineTable();
    if (!t) return false;
    t->seed(Api()->ctx, seed);
    return true;
}
}  // namespace Random::detail

// 入力。アクション名で読む: ゲーム設定の 入力 にアクション ("MoveX"、"Jump" ...) と、それぞれを
// 動かすもの (キー、マウスのボタン、ゲームパッド) が並ぶ。だからスクリプトを変えなくてもパッドが
// 使え、ビルドし直さなくてもキーを変えられる。一覧に無い名前は false / 0 (コンソールに
// 1 回だけ知らせる)。
namespace Input {
namespace detail {
inline const RmInputApi* Table() { return Part<RmInputApi>(RM_PART_INPUT, RM_PART_INPUT_VERSION); }
}  // namespace detail
// 今押されている (キー / ボタンのどれか。スティックは半分より倒したとき)。
inline bool Down(const char* action) {
    const RmInputApi* t = detail::Table();
    return t && t->down(Api()->ctx, action) != 0;
}
// このフレームで押された (押すごとに 1 回)。
inline bool Pressed(const char* action) {
    const RmInputApi* t = detail::Table();
    return t && t->pressed(Api()->ctx, action) != 0;
}
// このフレームで離された。
inline bool Released(const char* action) {
    const RmInputApi* t = detail::Table();
    return t && t->released(Api()->ctx, action) != 0;
}
// -1..1: キー / ボタンの 向き (例: ← -1、→ 1) を掛けて足したものと、スティックは倒した分。
inline float Axis(const char* action) {
    const RmInputApi* t = detail::Table();
    return t ? t->axis(Api()->ctx, action) : 0.0f;
}

// キーそのもの (rm::Key::Space、または VK_ の値)。上のアクション名のほうがよい。これらは
// ゲームパッドを見ない。
inline bool Down(int key) { return Api()->core->keyDown(Api()->ctx, key) != 0; }
inline bool Pressed(int key) { return Api()->core->keyPressed(Api()->ctx, key) != 0; }
inline bool Released(int key) { return Api()->core->keyReleased(Api()->ctx, key) != 0; }

// --- プレイヤー (4 人まで): 同じアクション。1 人のプレイヤーだけの ---------------------------
// player 0..3: そのスロットのゲームパッド (Windows はつないだ順にパッドへ番号を付ける)。
// ゲーム設定の キーボードとマウスのプレイヤー がその人なら、キーボードとマウスも (1P: 0)。
//   float x = rm::Input::Axis("MoveX", 1);   // 2P
namespace detail {
inline const RmInputApi2* Table2() { return Part<RmInputApi2>(RM_PART_INPUT, RM_PART_INPUT_VERSION2); }
}  // namespace detail
inline bool Down(const char* action, int player) {
    const RmInputApi2* t = detail::Table2();
    return t && t->down(Api()->ctx, action, player) != 0;
}
inline bool Pressed(const char* action, int player) {
    const RmInputApi2* t = detail::Table2();
    return t && t->pressed(Api()->ctx, action, player) != 0;
}
inline bool Released(const char* action, int player) {
    const RmInputApi2* t = detail::Table2();
    return t && t->released(Api()->ctx, action, player) != 0;
}
inline float Axis(const char* action, int player) {
    const RmInputApi2* t = detail::Table2();
    return t ? t->axis(Api()->ctx, action, player) : 0.0f;
}
// そのスロットにゲームパッドがある。
inline bool PadConnected(int player) {
    const RmInputApi2* t = detail::Table2();
    return t && t->padConnected(Api()->ctx, player) != 0;
}
// プレイヤーのパッドを `seconds` 秒震わせる (low: 左の重いモーター、high: 右の軽いモーター。0..1)。
// ゲームが止まる (または ■) と止まる。
inline void Vibrate(int player, float low, float high, float seconds) {
    if (const RmInputApi2* t = detail::Table2()) t->vibrate(Api()->ctx, player, low, high, seconds);
}

// --- プレイヤーが変えられるもの: 割り当て (キーコンフィグ) -----------------------------------
// ここで変えるまでは、ゲーム設定の 入力。SaveBindings でプレイヤーの PC に残り、ゲームは次の起動で
// 自分で読み戻す。操作は、キー (rm::Key::Space、VK_ の値)、マウスのボタン (rm::Key::MouseLeft)、
// パッドのもの (rm::Pad::A)。scale: 設定の 向き と同じ (-1 / 1)。
//   // 「Jump のキーを押してください」: 1 つ待ち、最初の割り当ての代わりに入れる
//   if (int c = rm::Input::AnyPressed(); c != 0) { rm::Input::SetBinding("Jump", 0, c); rm::Input::SaveBindings(); }
struct Binding {
    int control = 0;
    float scale = 1;
};
inline std::vector<Binding> Bindings(const char* action) {
    std::vector<Binding> out;
    const RmInputApi2* t = detail::Table2();
    if (!t) return out;
    const uint32_t n = t->bindingCount(Api()->ctx, action);
    for (uint32_t i = 0; i < n; ++i) {
        int32_t c = 0;
        float s = 1;
        if (t->binding(Api()->ctx, action, i, &c, &s)) out.push_back({c, s});
    }
    return out;
}
// `index` の割り当てを置き換える (index == 個数: 1 つ足す)。False: そのアクション / index が無い。
inline bool SetBinding(const char* action, int index, int control, float scale = 1) {
    const RmInputApi2* t = detail::Table2();
    return t && index >= 0 && t->setBinding(Api()->ctx, action, static_cast<uint32_t>(index), control, scale) != 0;
}
inline bool AddBinding(const char* action, int control, float scale = 1) {
    const RmInputApi2* t = detail::Table2();
    return t && t->setBinding(Api()->ctx, action, t->bindingCount(Api()->ctx, action), control, scale) != 0;
}
inline bool RemoveBinding(const char* action, int index) {
    const RmInputApi2* t = detail::Table2();
    return t && index >= 0 && t->removeBinding(Api()->ctx, action, static_cast<uint32_t>(index)) != 0;
}
// ゲーム設定のものに戻す (SaveBindings するまで保存しない)。
inline void ResetBindings() {
    if (const RmInputApi2* t = detail::Table2()) t->resetBindings(Api()->ctx);
}
inline bool SaveBindings() {
    const RmInputApi2* t = detail::Table2();
    return t && t->saveBindings(Api()->ctx) != 0;
}
inline bool LoadBindings() {
    const RmInputApi2* t = detail::Table2();
    return t && t->loadBindings(Api()->ctx) != 0;
}
// このフレームで押されたもの (キー、マウスのボタン、パッドのボタン、半分より倒したスティックや
// トリガー)。0: なし。*direction: 1、スティックを左 / 下に倒したときは -1。
inline int AnyPressed(int player = -1, float* direction = nullptr) {
    const RmInputApi2* t = detail::Table2();
    float d = 1;
    const int c = t ? t->anyPressed(Api()->ctx, player, &d) : 0;
    if (direction) *direction = d;
    return c;
}
// 操作の名前 ("Space"、"A"、"PadA"、"MouseLeft" ...): 何が割り当ててあるかを見せるため。
inline std::string ControlName(int control) {
    const RmInputApi2* t = detail::Table2();
    if (!t) return {};
    char buf[64];
    const uint32_t n = t->controlName(Api()->ctx, control, buf, sizeof(buf));
    return std::string(buf, n < sizeof(buf) ? n : sizeof(buf) - 1);
}

// --- パッドの種類とボタンの名前、プレイヤーとパッド ---------------------------------------------
// どのパッドも、ボタンは場所で同じ (rm::Pad::A = 下)。見せる名前は種類で違う (Xbox「A」・PS「×」・
// Switch「B」): 案内の文字はこれで作る。ゲームの設定の ボタンの表示 で種類を決めてもよい。
//   rm::Log::Info(rm::Input::ActionLabel("UISubmit", 0) + " で決定");   // PS: 「× で決定」、Switch: 「A で決定」
// パッドは、つないだ順にパッド 1..4 (抜くまで同じ番号)。始めは パッド n = n P で、SetPlayerPad で付け替える:
//   for (int pad = 0; pad < 4; ++pad) if (rm::Input::Pressed("UISubmit", pad)) rm::Input::SetPlayerPad(joined++, pad);
namespace detail {
inline const RmInputApi3* Table3() { return Part<RmInputApi3>(RM_PART_INPUT, RM_PART_INPUT_VERSION3); }
}  // namespace detail
// プレイヤー (-1: 誰でも) のパッドの種類 (つないでいない: Pad::Kind::None)。
inline Pad::Kind PadKind(int player = -1) {
    const RmInputApi3* t = detail::Table3();
    return t ? static_cast<Pad::Kind>(t->padKind(Api()->ctx, player)) : Pad::Kind::None;
}
// ボタンの名前を見せる種類 (ゲームの設定の ボタンの表示。自動ならそのパッド。つないでいない: Xbox)。
inline Pad::Kind ShownPadKind(int player = -1) {
    const RmInputApi3* t = detail::Table3();
    return t ? static_cast<Pad::Kind>(t->shownPadKind(Api()->ctx, player)) : Pad::Kind::Xbox;
}
// 操作の、そのプレイヤーに見せる名前 (rm::Pad::A -> "A" / "×" / "B"。キーは ControlName と同じ)。UTF-8。
inline std::string ControlLabel(int control, int player = -1) {
    const RmInputApi3* t = detail::Table3();
    if (!t) return ControlName(control);
    char buf[64];
    const uint32_t n = t->controlLabel(Api()->ctx, control, player, buf, sizeof(buf));
    return std::string(buf, n < sizeof(buf) ? n : sizeof(buf) - 1);
}
// アクションを押すボタンの名前 (パッドをつないでいればパッドの、でなければキーの最初の割り当て。
// UISubmit / UICancel は決定ボタンの設定のとおり)。割り当てが無い: ""。
inline std::string ActionLabel(const char* action, int player = -1) {
    const RmInputApi3* t = detail::Table3();
    if (!t) return {};
    char buf[64];
    const uint32_t n = t->actionLabel(Api()->ctx, action, player, buf, sizeof(buf));
    return std::string(buf, n < sizeof(buf) ? n : sizeof(buf) - 1);
}
// プレイヤー (0..3) が使うパッドの番号 (0..3) を変える。そのパッドを使っていた人とは入れ替わる。
inline bool SetPlayerPad(int player, int pad) {
    const RmInputApi3* t = detail::Table3();
    return t && t->setPlayerPad(Api()->ctx, player, pad) != 0;
}
inline int PlayerPad(int player) {
    const RmInputApi3* t = detail::Table3();
    return t ? t->playerPad(Api()->ctx, player) : player;
}

// --- キー設定の画面 (テンプレート「ゲーム UI の見本」の KeyConfig シーン) ----------------------------
// 画面の 1 行 = アクションと向き (MoveX の「左へ」は -1、「右へ」は 1。ジャンプのようなボタンは 1)。
// 列 = Device::Keys (キーボードとマウスのボタン) / Device::Pad。その行と列の割り当ては、その機器のもので
// 向きが合う最初のもの。スティックの軸まるごと (PadLeftStickX ...) は列に出ず、変えずにいつも効く。
//   rm::Input::HoldInput();                                    // 待つ間、毎フレーム: ゲームと UI に入力を渡さない
//   float dir = 1;
//   if (int c = rm::Input::AnyPressed(-1, &dir); c != 0 && rm::Input::DeviceOf(c) == rm::Input::Device::Keys)
//       rm::Input::SetRowControl("MoveX", -1, rm::Input::Device::Keys, c, dir);   // 「左へ」のキー
//   rm::Input::ControlLabel(rm::Input::RowControl("Jump", 1, rm::Input::Device::Pad));  // "A" / "×" ...
//   if (rm::Input::PlacesUsing(c, dir) > 1) ...                // ほかの所でも使っている (赤い枠で知らせる)
// 変えたものは SetBinding と同じく遊ぶ人のもの: SaveBindings で残り、LoadBindings で保存したものに戻る。
namespace detail {
inline const RmInputApi4* Table4() { return Part<RmInputApi4>(RM_PART_INPUT, RM_PART_INPUT_VERSION4); }
}  // namespace detail
enum class Device : int { None = -1, Keys = 0, Pad = 1 };
// そのコントロールの機器 (0: Device::None)。
inline Device DeviceOf(int control) {
    if (control > 0 && control < 0x100) return Device::Keys;
    if (control >= Pad::A && control <= Pad::RightStickRight) return Device::Pad;
    return Device::None;
}
// 行と列の割り当て (0: 無い)。
inline int RowControl(const char* action, float direction, Device device) {
    const RmInputApi4* t = detail::Table4();
    return t ? t->rowControl(Api()->ctx, action, direction, static_cast<int32_t>(device)) : 0;
}
// 行と列に入れる (前のものと置き換える。無ければ足す)。control / pressDirection: AnyPressed が返したもの
// (スティックは倒した向きのもの: 左に倒した -> 左スティックを左へ)。false: その列の機器のものでない。
inline bool SetRowControl(const char* action, float direction, Device device, int control, float pressDirection = 1) {
    const RmInputApi4* t = detail::Table4();
    return t && t->setRowControl(Api()->ctx, action, direction, static_cast<int32_t>(device), control, pressDirection) != 0;
}
// そのボタンを使っている所 (アクションと向き。UI のアクション UIUp ... は数えない) の数。2 以上: ぶつかっている。
struct Place {
    std::string action;
    float direction = 1;
};
inline int PlacesUsing(int control, float pressDirection = 1) {
    const RmInputApi4* t = detail::Table4();
    return t && control != 0 ? static_cast<int>(t->placesUsing(Api()->ctx, control, pressDirection, ~0u, nullptr, 0, nullptr)) : 0;
}
inline std::vector<Place> PlacesOf(int control, float pressDirection = 1) {
    std::vector<Place> out;
    const RmInputApi4* t = detail::Table4();
    if (!t || control == 0) return out;
    for (uint32_t i = 0;; ++i) {
        char buf[64];
        float d = 1;
        const uint32_t n = t->placesUsing(Api()->ctx, control, pressDirection, i, buf, sizeof(buf), &d);
        if (i >= n) break;
        out.push_back({buf, d});
    }
    return out;
}
// 次のフレームの入力をゲームとゲーム UI に渡さない (キーが押されるのを待つ間、毎フレーム呼ぶ。呼ばなくなった
// 次のフレームから元に戻る)。AnyPressed だけは読める。だから Enter・Esc・パッドの A / B も割り当てられる。
inline void HoldInput() {
    if (const RmInputApi4* t = detail::Table4()) t->holdInput(Api()->ctx);
}
}  // namespace Input

// ゲーム画面上のマウス: ゲーム設定の 画面 (DIP、左上が (0, 0)、y は下向き)。
//   if (rm::Mouse::Pressed()) { rm::Vec2 p = rm::Mouse::Position(); ... }
namespace Mouse {
namespace detail {
inline const RmMouseApi* Table() { return Part<RmMouseApi>(RM_PART_MOUSE, RM_PART_MOUSE_VERSION); }
inline const RmMouseApi2* Table2() { return Part<RmMouseApi2>(RM_PART_MOUSE, RM_PART_MOUSE_VERSION2); }
}  // namespace detail
// マウスがゲームの上にある (エディターのゲームビュー、ゲームのウィンドウ)。
inline bool OverGame() {
    float p[2];
    const RmMouseApi* t = detail::Table();
    return t && t->position(Api()->ctx, p) != 0;
}
// その位置 (ゲームの上にないときは、最後にあった位置)。
inline Vec2 Position() {
    float p[2] = {0, 0};
    if (const RmMouseApi* t = detail::Table()) t->position(Api()->ctx, p);
    return {p[0], p[1]};
}
// 前のフレームから動いた。
inline Vec2 Delta() {
    float p[2] = {0, 0};
    if (const RmMouseApi* t = detail::Table()) t->delta(Api()->ctx, p);
    return {p[0], p[1]};
}
// このフレームのホイールの目盛り (+: 自分から向こうへ回した)。
inline float Wheel() {
    const RmMouseApi* t = detail::Table();
    return t ? t->wheel(Api()->ctx) : 0.0f;
}
inline Vec2 ScreenSize() {
    float p[2] = {0, 0};
    if (const RmMouseApi* t = detail::Table()) t->screenSize(Api()->ctx, p);
    return {p[0], p[1]};
}
// 0 から 1 での位置 ((0, 0) が左上、(1, 1) が右下)。
inline Vec2 ViewportPosition() {
    const Vec2 s = ScreenSize(), p = Position();
    return {s.x > 0 ? p.x / s.x : 0.0f, s.y > 0 ? p.y / s.y : 0.0f};
}
// ボタン: 0 左、1 右、2 真ん中 (ゲームの上にあるときだけ)。
inline int ButtonKey(int button) { return button == 1 ? Key::MouseRight : button == 2 ? Key::MouseMiddle : Key::MouseLeft; }
inline bool Down(int button = 0) { return Input::Down(ButtonKey(button)); }
inline bool Pressed(int button = 0) { return Input::Pressed(ButtonKey(button)); }
inline bool Released(int button = 0) { return Input::Released(ButtonKey(button)); }
// カーソルを見せる / 隠す (ゲームの上にあるあいだ)。
inline void SetVisible(bool visible) {
    if (const RmMouseApi2* t = detail::Table2()) t->setVisible(Api()->ctx, visible ? 1 : 0);
}
inline bool Visible() {
    const RmMouseApi2* t = detail::Table2();
    return t ? t->visible(Api()->ctx) != 0 : true;
}
// カーソルを隠してゲームの窓に閉じ込める (FPS や TPS の視点。Delta は端で止まらない)。
// 窓が前でなくなったときや、エディターの Play で Esc を押したときはエンジンが放す (Locked() が false に
// なる)。閉じ込め直すには、クリックのときなどにもう一度 SetLocked(true)。
//   if (!rm::Mouse::Locked() && rm::Mouse::Pressed()) rm::Mouse::SetLocked(true);
inline void SetLocked(bool locked) {
    if (const RmMouseApi2* t = detail::Table2()) t->setLocked(Api()->ctx, locked ? 1 : 0);
}
inline bool Locked() {
    const RmMouseApi2* t = detail::Table2();
    return t && t->locked(Api()->ctx) != 0;
}
}  // namespace Mouse

// --- 時間 ---------------------------------------------------------------------------------------
// 時間の倍率: 1 ふつう、0.5 スロー、0 停止 (ポーズ メニュー)。ゲームのすべての dt にこれを掛ける
// (Tick、システム、物理、パーティクル)。0 でも Tick は呼ばれる。
inline float TimeScale() {
    const RmTimeApi* t = Part<RmTimeApi>(RM_PART_TIME, RM_PART_TIME_VERSION);
    return t ? t->scale(Api()->ctx) : 1.0f;
}
inline void SetTimeScale(float scale) {
    if (const RmTimeApi* t = Part<RmTimeApi>(RM_PART_TIME, RM_PART_TIME_VERSION)) t->setScale(Api()->ctx, scale);
}
// このフレームの実際の秒数と、ゲームが始まってからの秒数 (時間の倍率は数えない)。
inline float UnscaledDeltaTime() {
    const RmTimeApi* t = Part<RmTimeApi>(RM_PART_TIME, RM_PART_TIME_VERSION);
    return t ? t->unscaledDeltaTime(Api()->ctx) : 0.0f;
}
inline double UnscaledTime() {
    const RmTimeApi* t = Part<RmTimeApi>(RM_PART_TIME, RM_PART_TIME_VERSION);
    return t ? t->unscaledTime(Api()->ctx) : 0.0;
}
// これより前に Play したフレーム数 (最初のフレームは 0)。
inline uint64_t FrameCount() {
    const RmTimeApi* t = Part<RmTimeApi>(RM_PART_TIME, RM_PART_TIME_VERSION);
    return t ? t->frameCount(Api()->ctx) : 0;
}

// --- ヒットストップと物ごとの時間の速さ -------------------------------------------------------
// 攻撃が当たった瞬間、当てた物と当たった物だけを一瞬止める (全体の時間の速さは変えない。UI と音は止まらない)。
//   void Sword::OnHit(rm::Entity self, rm::Entity other) {
//       rm::HitStop({self, other}, 0.08f, {.tremor = 0.05f, .cameraShake = 0.2f});
//   }
// 止まる物: その物と子のスクリプトの dt (Tick は呼ばれ続ける: dt が 0)・アニメーション・パーティクル・Tween・
// 回り続ける・物理の剛体 (速さを覚えて、終わったら戻す)・キャラクター。止める時間はゲームの時間で減る
// (SetTimeScale(0) のポーズの間は減らない)。止めている間にもう一度呼ぶと長い方。
struct HitStopLook {
    float tremor = 0;       // 止めている間の震えの強さ (位置の単位: 3D は横と奥、2D は横。弱まって 0 へ)。0: 震えない
    float cameraShake = 0;  // 今のゲームのカメラを揺らす強さ (rm::Camera::Shake と同じ単位)。0: 揺らさない
};
namespace detail {
inline const RmTimeApi2* Time2() { return Part<RmTimeApi2>(RM_PART_TIME, RM_PART_TIME_VERSION2); }
}  // namespace detail
inline void HitStop(Entity e, float seconds, HitStopLook look = {}) {
    if (const RmTimeApi2* t = detail::Time2()) t->hitStop(Api()->ctx, e.id, seconds, look.tremor, look.cameraShake);
}
inline void HitStop(std::initializer_list<Entity> es, float seconds, HitStopLook look = {}) {
    bool first = true;
    for (const Entity& e : es) {
        HitStop(e, seconds, {look.tremor, first ? look.cameraShake : 0.0f});  // (カメラは 1 回だけ)
        first = false;
    }
}
// 止めるのをやめる (残りを 0 に)。
inline void CancelHitStop(Entity e) { HitStop(e, 0.0f); }
// 残りの秒数 (その物自身。0: 止めていない)。
inline float HitStopLeft(Entity e) {
    const RmTimeApi2* t = detail::Time2();
    return t ? t->hitStopLeft(Api()->ctx, e.id) : 0.0f;
}
// その物 (と子) だけの時間の速さ: 1 ふつう、0.5 ゆっくり、0 止める (0..100)。全体の SetTimeScale にさらに掛かる。
// 物理は 0 (止める) だけが効く (0 と 1 の間は、物理ではふつうの速さ)。
inline void SetLocalTimeScale(Entity e, float scale) {
    if (const RmTimeApi2* t = detail::Time2()) t->setLocalScale(Api()->ctx, e.id, scale);
}
inline float LocalTimeScale(Entity e) {
    const RmTimeApi2* t = detail::Time2();
    return t ? t->localScale(Api()->ctx, e.id) : 1.0f;
}
// 今その物が進む速さ (親の速さも掛け、止めていれば 0)。
inline float EffectiveTimeScale(Entity e) {
    const RmTimeApi2* t = detail::Time2();
    return t ? t->effectiveScale(Api()->ctx, e.id) : 1.0f;
}

// --- コルーチンとタイマー -------------------------------------------------------------------
// 途中で待つ関数 (C++20 の co_await): rm::Task を返す関数として書く:
//
//   rm::Task Blink(rm::Entity self) {
//       for (int i = 0; i < 5; ++i) {
//           self.SetActive(false);
//           co_await rm::WaitSeconds(0.2f);
//           self.SetActive(true);
//           co_await rm::WaitSeconds(0.2f);
//       }
//   }
//   void Player::OnHit(rm::Entity self, rm::Entity) { rm::StartCoroutine(Blink(self)); }
//
// 最初の co_await までは今すぐ動き、そのあと待ちが終わったら、このフレームの Tick の後で続きが動く。
// これを始めたスクリプトのものになる: そのスクリプトの EndPlay (エンティティを壊した、切った、
// シーンを切り替えた、■) で止まる。だからメンバー関数の `this` は、動いている間ずっと有効だ。
// Play 中にスクリプトを作り直すと、すべてのコルーチンが止まる (OnReloaded でまた始めてもよい)。
// 待ち: WaitSeconds (ゲーム内の時間)、WaitRealSeconds (実際の時間: 時間の倍率 0 のポーズ メニュー用)、
// NextFrame / WaitFrames、WaitUntil / WaitWhile (条件を 1 フレームに 1 回調べる)、そして
// Coroutine (それが終わるまで)。タイマー: rm::After(2.0f, [] { ... }) と rm::Every(1.0f, [] { ... })。
class Task;
namespace detail {
inline const RmCoroutinesApi* Co() { return Part<RmCoroutinesApi>(RM_PART_COROUTINES, RM_PART_COROUTINES_VERSION); }
}  // namespace detail

// 始めたコルーチン (その id で): Running()、Stop()。co_await すると、終わるまで待つ。
struct Coroutine {
    uint64_t id = 0;
    bool Running() const {
        const RmCoroutinesApi* c = detail::Co();
        return id != 0 && c && c->running(Api()->ctx, id) != 0;
    }
    void Stop() const {
        if (const RmCoroutinesApi* c = detail::Co(); c && id != 0) c->stop(Api()->ctx, id);
    }
    bool await_ready() const noexcept { return !Running(); }
    template <class H>
    void await_suspend(H h) const noexcept {
        h.promise().wait = RmWait{RmWait_Coroutine, 0, 0.0, id};
    }
    void await_resume() const noexcept {}
};

class Task {
public:
    struct promise_type {
        RmWait wait{RmWait_Frames, 1, 0.0, 0};
        std::function<bool()> until;  // WaitUntil: 続きを動かす前に 1 フレームに 1 回調べる
        Task get_return_object() { return Task(std::coroutine_handle<promise_type>::from_promise(*this)); }
        std::suspend_always initial_suspend() noexcept { return {}; }  // (StartCoroutine が動かす)
        std::suspend_always final_suspend() noexcept { return {}; }
        void return_void() noexcept {}
        void unhandled_exception() { throw; }  // (エンジンが止め、コンソールに知らせる)
    };
    using Handle = std::coroutine_handle<promise_type>;
    explicit Task(Handle h) : h_(h) {}
    Task(Task&& o) noexcept : h_(o.h_) { o.h_ = {}; }
    Task& operator=(Task&& o) noexcept {
        if (this != &o) {
            if (h_) h_.destroy();
            h_ = o.h_;
            o.h_ = {};
        }
        return *this;
    }
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;
    ~Task() {
        if (h_) h_.destroy();  // (一度も始めていない)
    }
    Handle Release() {
        Handle h = h_;
        h_ = {};
        return h;
    }

    // エンジンはこれらを通してコルーチンを動かす (RmCoroutinesApi::start)。
    static int Resume(void* frame, RmWait* next) {
        Handle h = Handle::from_address(frame);
        promise_type& p = h.promise();
        if (p.until) {
            if (!p.until()) {
                *next = RmWait{RmWait_Frames, 1, 0.0, 0};
                return 1;
            }
            p.until = nullptr;
        }
        p.wait = RmWait{RmWait_Frames, 1, 0.0, 0};
        h.resume();
        if (h.done()) return 0;
        *next = p.wait;
        return 1;
    }
    static void Destroy(void* frame) { Handle::from_address(frame).destroy(); }

private:
    Handle h_;
};

namespace detail {
struct WaitFor {
    RmWait wait;
    bool await_ready() const noexcept { return false; }
    void await_suspend(Task::Handle h) const noexcept { h.promise().wait = wait; }
    void await_resume() const noexcept {}
};
struct WaitCondition {
    std::function<bool()> ready;
    bool await_ready() const { return ready(); }
    void await_suspend(Task::Handle h) {
        h.promise().wait = RmWait{RmWait_Frames, 1, 0.0, 0};
        h.promise().until = std::move(ready);
    }
    void await_resume() const noexcept {}
};
}  // namespace detail

// rm::Task の中で、これらのどれかを co_await する。
inline detail::WaitFor WaitSeconds(float seconds) { return {RmWait{RmWait_Seconds, 0, static_cast<double>(seconds), 0}}; }
inline detail::WaitFor WaitRealSeconds(float seconds) { return {RmWait{RmWait_RealSeconds, 0, static_cast<double>(seconds), 0}}; }
inline detail::WaitFor NextFrame() { return {RmWait{RmWait_Frames, 1, 0.0, 0}}; }
inline detail::WaitFor WaitFrames(int frames) { return {RmWait{RmWait_Frames, frames > 1 ? static_cast<uint32_t>(frames) : 1u, 0.0, 0}}; }
template <class F>
detail::WaitCondition WaitUntil(F condition) {
    return {std::function<bool()>(std::move(condition))};
}
template <class F>
detail::WaitCondition WaitWhile(F condition) {
    return {std::function<bool()>([c = std::move(condition)]() mutable { return !c(); })};
}

// 始める (最初の待ちまで今すぐ動く)。返った Coroutine で止めたり、待ったりする。
inline Coroutine StartCoroutine(Task task) {
    Task::Handle h = task.Release();
    if (!h) return {};
    const RmCoroutinesApi* c = detail::Co();
    if (!c) {
        h.destroy();
        return {};
    }
    return {c->start(Api()->ctx, h.address(), &Task::Resume, &Task::Destroy)};
}
// 今動いているスクリプトのコルーチンすべて。
inline void StopAllCoroutines() {
    if (const RmCoroutinesApi* c = detail::Co()) c->stopAll(Api()->ctx);
}

namespace detail {
template <class F>
Task AfterTask(float seconds, bool real, F f) {
    if (real) {
        co_await WaitRealSeconds(seconds);
    } else {
        co_await WaitSeconds(seconds);
    }
    f();
}
template <class F>
Task EveryTask(float seconds, int times, bool real, F f) {
    for (int i = 0; times < 0 || i < times; ++i) {
        if (real) {
            co_await WaitRealSeconds(seconds);
        } else {
            co_await WaitSeconds(seconds);
        }
        f();
    }
}
}  // namespace detail
// タイマー: `seconds` 秒のゲーム内の時間の後に `f` (realTime: 実際の秒数)、または `seconds` ごとに
// (`times` 回。-1: 止めるまで)。始めたスクリプトのものになる。コルーチンと同じ。
//   rm::After(3.0f, [self] { self.Destroy(); });
//   rm::Coroutine spawning = rm::Every(0.5f, [this] { Spawn(); });   ... spawning.Stop();
template <class F>
Coroutine After(float seconds, F f, bool realTime = false) {
    return StartCoroutine(detail::AfterTask(seconds, realTime, std::move(f)));
}
template <class F>
Coroutine Every(float seconds, F f, int times = -1, bool realTime = false) {
    return StartCoroutine(detail::EveryTask(seconds, times, realTime, std::move(f)));
}

// --- イベント -------------------------------------------------------------------------------------
// それを欲しがるスクリプトへ、名前で送るメッセージ。次のようなスクリプトが
//     void OnEvent(rm::Entity self, const rm::Event& e) { if (e.Is("Damage")) hp -= e.number; }
// このフレームの Tick の後に (スクリプトの順で) 受け取る。送り手は、誰が聞いているかを知らない。
//   rm::Events::Send("GameOver");                          // すべてのエンティティへ
//   rm::Events::SendTo(enemy, "Damage", 3);                // そのエンティティのスクリプトだけへ
//   rm::Events::SendDown(ui, "Show");                      // そのエンティティと、その下のすべてへ
struct Event {
    std::string_view name;  // (OnEvent の間だけ有効: 残したいものはコピーする)
    Entity sender;          // どのスクリプトが送ったか (無効: エンジン)
    double number = 0;
    std::string_view text;
    Entity entity;          // 運んでいるエンティティ (無効: なし)
    bool Is(std::string_view n) const { return name == n; }
};
namespace Events {
namespace detail {
inline void Send(uint32_t scope, Entity target, std::string_view name, double number, std::string_view text, Entity entity) {
    const RmEventsApi* t = Part<RmEventsApi>(RM_PART_EVENTS, RM_PART_EVENTS_VERSION);
    if (!t) return;
    const std::string n(name);
    t->send(Api()->ctx, scope, target.id, n.c_str(), number, text.data(), text.size(), entity.id);
}
}  // namespace detail
inline void Send(std::string_view name, double number = 0, std::string_view text = {}, Entity entity = Entity()) {
    detail::Send(0, Entity(), name, number, text, entity);
}
inline void SendTo(Entity target, std::string_view name, double number = 0, std::string_view text = {}, Entity entity = Entity()) {
    detail::Send(1, target, name, number, text, entity);
}
inline void SendDown(Entity target, std::string_view name, double number = 0, std::string_view text = {}, Entity entity = Entity()) {
    detail::Send(2, target, name, number, text, entity);
}
}  // namespace Events

// --- エンティティ: タグ、レイヤー、親 -------------------------------------------------------------
namespace detail {
inline const RmEntityApi* EntityPart() { return Part<RmEntityApi>(RM_PART_ENTITY, RM_PART_ENTITY_VERSION); }
inline std::string Text(uint32_t (*get)(void*, RmEntityId, char*, uint32_t), RmEntityId e) {
    char buf[128];
    const uint32_t n = get(Api()->ctx, e, buf, sizeof(buf));
    if (n < sizeof(buf)) return std::string(buf, n);
    std::string s(n + 1, '\0');
    get(Api()->ctx, e, s.data(), n + 1);
    s.resize(n);
    return s;
}
inline std::vector<Entity> Ids(uint32_t n, const std::vector<RmEntityId>& ids) {
    std::vector<Entity> out;
    for (uint32_t i = 0; i < n && i < ids.size(); ++i) out.push_back(Entity(ids[i]));
    return out;
}
}  // namespace detail

inline void Entity::SetName(std::string_view name) const {
    const std::string n(name);
    if (const RmEntityApi* t = detail::EntityPart()) t->setName(Api()->ctx, id, n.c_str());
}
inline bool Entity::SetParent(Entity parent, bool keepWorld) const {
    const RmEntityApi* t = detail::EntityPart();
    return t && t->setParent(Api()->ctx, id, parent.id, keepWorld ? 1 : 0, -1) != 0;
}
inline std::vector<Entity> Entity::Children() const {
    const RmEntityApi* t = detail::EntityPart();
    if (!t) return {};
    std::vector<RmEntityId> ids(16);
    uint32_t n = t->children(Api()->ctx, id, ids.data(), static_cast<uint32_t>(ids.size()));
    if (n > ids.size()) {
        ids.resize(n);
        n = t->children(Api()->ctx, id, ids.data(), static_cast<uint32_t>(ids.size()));
    }
    return detail::Ids(n, ids);
}
inline Entity Entity::FindChild(std::string_view path) const {
    Entity at = *this;
    while (!path.empty()) {
        const size_t slash = path.find('/');
        const std::string_view name = path.substr(0, slash);
        Entity found;
        for (const Entity& c : at.Children()) {
            if (c.Name() == name) {
                found = c;
                break;
            }
        }
        if (found.id == 0) return Entity();
        at = found;
        path = slash == std::string_view::npos ? std::string_view() : path.substr(slash + 1);
    }
    return at.id == id ? Entity() : at;
}
inline std::string Entity::Tag() const {
    const RmEntityApi* t = detail::EntityPart();
    return t ? detail::Text(t->getTag, id) : std::string();
}
inline void Entity::SetTag(std::string_view tag) const {
    const std::string s(tag);
    if (const RmEntityApi* t = detail::EntityPart()) t->setTag(Api()->ctx, id, s.c_str());
}
inline std::string Entity::Layer() const {
    const RmEntityApi* t = detail::EntityPart();
    return t ? detail::Text(t->getLayer, id) : std::string();
}
inline void Entity::SetLayer(std::string_view layer) const {
    const std::string s(layer);
    if (const RmEntityApi* t = detail::EntityPart()) t->setLayer(Api()->ctx, id, s.c_str());
}

// このタグを持つすべてのエンティティ (階層の順) と、その最初の 1 つ (無効: なし)。
inline std::vector<Entity> FindAllWithTag(std::string_view tag) {
    const RmEntityApi* t = detail::EntityPart();
    if (!t) return {};
    const std::string s(tag);
    std::vector<RmEntityId> ids(16);
    uint32_t n = t->findWithTag(Api()->ctx, s.c_str(), ids.data(), static_cast<uint32_t>(ids.size()));
    if (n > ids.size()) {
        ids.resize(n);
        n = t->findWithTag(Api()->ctx, s.c_str(), ids.data(), static_cast<uint32_t>(ids.size()));
    }
    return detail::Ids(n, ids);
}
inline Entity FindWithTag(std::string_view tag) {
    const RmEntityApi* t = detail::EntityPart();
    if (!t) return Entity();
    const std::string s(tag);
    RmEntityId first = 0;
    return t->findWithTag(Api()->ctx, s.c_str(), &first, 1) > 0 ? Entity(first) : Entity();
}
// シーンの一番上のエンティティ。階層の順。
inline std::vector<Entity> Roots() { return Entity().Children(); }
// レイヤーの番号 ("" は 0、ゲーム設定の レイヤー は 1、2 ...。-1: 無い)。マスクには 1 << n。
inline int LayerIndex(std::string_view layer) {
    const RmEntityApi* t = detail::EntityPart();
    const std::string s(layer);
    return t ? t->layerIndex(Api()->ctx, s.c_str()) : -1;
}

// シーンの切り替えの演出 (Game::LoadScene の 2 つ目の引数)。指定しない LoadScene はゲームの設定の既定の演出。
//   rm::Game::LoadScene("Stage", rm::Transition::Fade(0.5f));                         // 黒へ暗くなって明るくなる
//   rm::Game::LoadScene("Stage", rm::Transition::Wipe(0.8f, 90).Reveal());            // 上から下へ、次のシーンがのぞく
//   rm::Game::LoadScene("Stage", rm::Transition::Iris(1.0f, true).Ease(rm::Transition::Curve::InOut));  // 星の形
//   rm::Game::LoadScene("Stage", rm::Transition::RuleImage(rule, 1.0f, 0.2f));        // rule: RM_PROPERTY の rm::ImageRef
// 演出は実時間で進む (SetTimeScale(0) でも止まらない)。演出の間は UI のボタンを押せず、ほかの切り替えは捨てられる
// (Game::Transitioning() で分かる)。スクリプトは動き続ける。数はエンジンが範囲に収める (秒 0〜30 ...)。
struct Transition {
    enum class Kind : int { Cut = 0, Fade, CrossFade, Wipe, Iris, Slide, Mosaic, Crack, RuleImage };
    enum class Curve : int { Linear = 0, In, Out, InOut, Bounce, Back };  // 速さの曲線
    enum class Direction : int { Left = 0, Right, Up, Down };              // スライドで前の画面が出ていく向き
    Kind kind = Kind::Fade;
    float seconds = 0.6f;
    Color color{0, 0, 0, 1};  // 幕の色 (フェード・ワイプとアイリスの単色の幕)
    Curve curve = Curve::Linear;
    bool reveal = false;      // ワイプ・アイリス: 次のシーンがのぞく (false: 単色の幕が閉じてから開く)
    float angle = 0;          // ワイプ: 帯の進む向き (度。0 = 左から右、90 = 上から下)
    bool star = false;        // アイリス: 星の形 (false: 丸)
    Direction direction = Direction::Left;
    float cell = 40;          // モザイク: 一番粗いときのマス目 (DIP)
    float shardSize = 0.15f;  // 画面割れ: 破片の大きさ (画面の短い辺に対する割合。256 個まで)
    ImageRef image;           // 絵で切る: 白黒の絵 (暗い所から順に次のシーン)
    float softness = 0.1f;    // 絵で切る: 境目のぼかし (0 = くっきり)

    static Transition Cut() { return Make(Kind::Cut, 0); }
    static Transition Fade(float s = 0.6f, Color c = Color{0, 0, 0, 1}) {
        Transition t = Make(Kind::Fade, s);
        t.color = c;
        return t;
    }
    static Transition CrossFade(float s = 0.6f) { return Make(Kind::CrossFade, s); }
    static Transition Wipe(float s = 0.6f, float degrees = 0) {
        Transition t = Make(Kind::Wipe, s);
        t.angle = degrees;
        return t;
    }
    static Transition Iris(float s = 0.8f, bool starShape = false) {
        Transition t = Make(Kind::Iris, s);
        t.star = starShape;
        return t;
    }
    static Transition Slide(float s = 0.6f, Direction d = Direction::Left) {
        Transition t = Make(Kind::Slide, s);
        t.direction = d;
        return t;
    }
    static Transition Mosaic(float s = 0.8f, float biggestCell = 40) {
        Transition t = Make(Kind::Mosaic, s);
        t.cell = biggestCell;
        return t;
    }
    static Transition Crack(float s = 1.2f, float shard = 0.15f) {
        Transition t = Make(Kind::Crack, s);
        t.shardSize = shard;
        return t;
    }
    static Transition RuleImage(const ImageRef& rule, float s = 1.0f, float soft = 0.1f) {
        Transition t = Make(Kind::RuleImage, s);
        t.image = rule;
        t.softness = soft;
        return t;
    }
    // 続けて書ける変え方: rm::Transition::Wipe(0.8f).Reveal().Ease(rm::Transition::Curve::Out)
    Transition& Reveal(bool on = true) {
        reveal = on;
        return *this;
    }
    Transition& Ease(Curve c) {
        curve = c;
        return *this;
    }
    // 境目 (エンジンへ渡す形)。
    RmTransition ToAbi() const {
        RmTransition t{};
        t.size = sizeof(RmTransition);
        t.kind = static_cast<int32_t>(kind);
        t.seconds = seconds;
        t.color[0] = color.r, t.color[1] = color.g, t.color[2] = color.b, t.color[3] = color.a;
        t.ease = static_cast<int32_t>(curve);
        t.reveal = reveal ? 1 : 0;
        t.angle = angle;
        t.shape = star ? 1 : 0;
        t.direction = static_cast<int32_t>(direction);
        t.cell = cell;
        t.shardSize = shardSize;
        std::memcpy(t.image, image.guid, sizeof(t.image));
        t.image[sizeof(t.image) - 1] = 0;
        t.softness = softness;
        return t;
    }

private:
    static Transition Make(Kind k, float s) {
        Transition t;
        t.kind = k;
        t.seconds = s;
        return t;
    }
};

namespace Game {
// 今ゲームが見通すカメラと、その切り替え (カメラ部品を持つエンティティ)。
inline Entity Camera() { return Entity(Api()->core->camera(Api()->ctx)); }
inline void SetCamera(Entity camera) { Api()->core->setCamera(Api()->ctx, camera.id); }

// シーン。ゲームのシーンは、エディターの シーン パネルの一覧 (その順)。シーンの名前はファイルの名前
// ("Assets/Scenes/Stage.rmscene" -> "Stage")。LoadScene はこのフレームの終わりに切り替える: このシーンの
// 全スクリプトの EndPlay、新しいシーンを読む、そのスクリプトの BeginPlay の順。
// そんなシーンが無ければ False (コンソールに警告)。
inline bool LoadScene(std::string_view name) {
    const std::string n(name);
    return Api()->core->loadScene(Api()->ctx, n.c_str()) != 0;
}
inline bool LoadScene(int index) { return Api()->core->loadSceneAt(Api()->ctx, index) != 0; }
// 演出つき (rm::Transition)。演出を知らない古いエンジンでは、ゲームの設定の既定の演出で切り替える。切り替えの途中
// (Transitioning) に頼むと捨てられて false (コンソールに 1 回知らせる)。
inline bool LoadScene(std::string_view name, const Transition& how) {
    const std::string n(name);
    if (const RmGameApi2* g = Part<RmGameApi2>(RM_PART_GAME, RM_PART_GAME_VERSION2)) {
        const RmTransition t = how.ToAbi();
        return g->loadScene(Api()->ctx, n.c_str(), &t) != 0;
    }
    return Api()->core->loadScene(Api()->ctx, n.c_str()) != 0;
}
inline bool LoadScene(int index, const Transition& how) {
    if (const RmGameApi2* g = Part<RmGameApi2>(RM_PART_GAME, RM_PART_GAME_VERSION2)) {
        const RmTransition t = how.ToAbi();
        return g->loadSceneAt(Api()->ctx, index, &t) != 0;
    }
    return Api()->core->loadSceneAt(Api()->ctx, index) != 0;
}
// シーンの切り替えを頼んだ後で、その演出が終わるまで true (その間 UI のボタンは押せず、ほかの切り替えは捨てられる)。
inline bool Transitioning() {
    const RmGameApi2* g = Part<RmGameApi2>(RM_PART_GAME, RM_PART_GAME_VERSION2);
    return g && g->transitioning(Api()->ctx) != 0;
}
// このフレームの後にゲームを終える (書き出したゲームはウィンドウが閉じ、エディターの Play は ■ のように止まる)。
inline void Quit() {
    if (const RmGameApi* g = Part<RmGameApi>(RM_PART_GAME, RM_PART_GAME_VERSION)) g->quit(Api()->ctx);
}
// 今 Play しているシーン: その名前、一覧での位置 (0 = 最初。-1: 一覧に無い)、ゲームが持つシーンの数。
inline std::string SceneName() {
    char buf[256];
    const uint32_t n = Api()->core->sceneName(Api()->ctx, buf, sizeof(buf));
    if (n < sizeof(buf)) return std::string(buf, n);
    std::string s(n + 1, '\0');
    Api()->core->sceneName(Api()->ctx, s.data(), n + 1);
    s.resize(n);
    return s;
}
inline int SceneIndex() { return Api()->core->sceneIndex(Api()->ctx); }
inline int SceneCount() { return Api()->core->sceneCount(Api()->ctx); }

// --- シーンを裏で読む・重ねて読む・切り替えても残す (docs/SCENE_LOADING.md) ---------------------------------
// LoadScene は裏で読む: シーンのファイル・モデル・画像・音を読み終え、GPU に上げてから切り替わる (数フレーム後になることがある)。
// その間、幕の演出は閉じたまま待ち (ゲームの設定の「読み込み中のシーン」があれば、その間それを見せる)、カットは今のシーンが
// 動き続ける。
namespace detail {
inline const RmGameApi3* Game3() { return Part<RmGameApi3>(RM_PART_GAME, RM_PART_GAME_VERSION3); }
}  // namespace detail
// 先に裏で読んでおく (切り替えない)。後の LoadScene(name) はすぐ切り替わる。古いエンジンでは何もしない。
//   void BeginPlay() { rm::Game::Preload("Stage2"); }   // ゴールに着いたら LoadScene("Stage2") がすぐ
inline bool Preload(std::string_view name) {
    const std::string n(name);
    const RmGameApi3* g = detail::Game3();
    return g && g->preload(Api()->ctx, n.c_str()) != 0;
}
// 読んでいるシーンの進み具合 0..1 (読んでいない: 1。戻らない)。読み込み中のシーンのバーに:
//   const float p = rm::Game::LoadProgress();   // 0..1 をバーの幅に
inline float LoadProgress() {
    const RmGameApi3* g = detail::Game3();
    return g ? g->loadProgress(Api()->ctx) : 1.0f;
}
// 読んでいる途中か / そのシーンの名前 ("Now Loading Stage2")。読んでいなければ false / ""。
inline bool Loading() {
    const RmGameApi3* g = detail::Game3();
    return g && g->loading(Api()->ctx) != 0;
}
inline std::string LoadingScene() {
    const RmGameApi3* g = detail::Game3();
    if (!g) return {};
    char buf[256];
    const uint32_t n = g->loadingScene(Api()->ctx, buf, sizeof(buf));
    if (n < sizeof(buf)) return std::string(buf, n);
    std::string s(n + 1, '\0');
    g->loadingScene(Api()->ctx, s.data(), n + 1);
    s.resize(n);
    return s;
}
// 今のシーンに別のシーンを重ねて読む (Play 中だけ。エディターのシーンは 1 つのまま)。裏で読み、読み終わったフレームの後で
// 足す (その物は新しい id になり、スクリプトは BeginPlay)。今のシーン・もう足したシーン・切り替えの途中は false (コンソールに
// 1 回)。古いエンジンでは false。LoadScene で切り替えると、足したシーンも一緒に消える (残す物を除く)。
inline bool AddScene(std::string_view name) {
    const std::string n(name);
    const RmGameApi3* g = detail::Game3();
    return g && g->addScene(Api()->ctx, n.c_str()) != 0;
}
// 重ねて読んだシーンの物を全部消す (フレームの終わりに EndPlay)。「残す」を付けた物は消さない。いつも読むシーンは外せない。
inline bool RemoveScene(std::string_view name) {
    const std::string n(name);
    const RmGameApi3* g = detail::Game3();
    return g && g->removeScene(Api()->ctx, n.c_str()) != 0;
}
// 重ねて読み終わっているか (AddScene の後、読み終わるまでは false)。
inline bool SceneAdded(std::string_view name) {
    const std::string n(name);
    const RmGameApi3* g = detail::Game3();
    return g && g->sceneAdded(Api()->ctx, n.c_str()) != 0;
}
// シーンを切り替えても、このエンティティ (と中のもの全部) を次のシーンへ移す (今だけ: シーンのファイルには保存しない。
// インスペクターの「シーンを切り替えても残す」と同じ印)。移った物の id はそのまま、スクリプトは EndPlay も BeginPlay も
// 受けずに動き続ける。keep = false で外す。同じ名前の物が 2 つになっても消さない (1 つにしたいときは IsKept などで調べる)。
inline bool Keep(Entity e, bool keep = true) {
    const RmGameApi3* g = detail::Game3();
    return g && g->keep(Api()->ctx, e.id, keep ? 1 : 0) != 0;
}
// それか親のどれかに「シーンを切り替えても残す」が付いている。
inline bool IsKept(Entity e) {
    const RmGameApi3* g = detail::Game3();
    return g && g->isKept(Api()->ctx, e.id) != 0;
}
}  // namespace Game

// 物の見た目。3D の物 (メッシュ) も 2D の物 (スプライト) も同じ関数で (どちらかは気にしなくてよい)。
//   rm::Object::SetColor(self, {1, 0.3f, 0.3f, 1});   // 赤っぽく (白でそのまま)
//   rm::Object::SetAlpha(self, 0.5f);                 // 半分透ける (0 で見えない)
namespace Object {
namespace detail {
inline const RmObjectApi* ApiObject() {
    static const RmObjectApi* api = Part<RmObjectApi>(RM_PART_OBJECT, RM_PART_OBJECT_VERSION);
    return api;
}
}  // namespace detail

// 物の「色」: モデル・マテリアル・画像の色に掛ける色と透明度 (インスペクターのメッシュ / スプライトの「色」)。
// 色を持つ部品が無い物は白 {1, 1, 1, 1}。
inline Color GetColor(Entity e) {
    float c[4] = {1, 1, 1, 1};
    if (const RmObjectApi* o = detail::ApiObject()) o->color(Api()->ctx, e.id, c);
    return {c[0], c[1], c[2], c[3]};
}
// 色を変える (0..1 に収める。Play を止めるとインスペクターの値に戻る)。false: 色を持つ部品が無い。
inline bool SetColor(Entity e, Color color) {
    const float c[4] = {color.r, color.g, color.b, color.a};
    const RmObjectApi* o = detail::ApiObject();
    return o && o->setColor(Api()->ctx, e.id, c) != 0;
}
// 透明度だけ (色はそのまま): 1 = そのまま、0 = 見えない。
inline bool SetAlpha(Entity e, float alpha) {
    Color c = GetColor(e);
    c.a = alpha;
    return SetColor(e, c);
}
}  // namespace Object

// デバッグの文字 - スクリプトが何をしているかを見るための文字 (線は RM3D.h / RM2D.h の rm::Debug::Line …)。
// 動いている間はエディターのゲームビューが出し、書き出したゲームではデバッグコンソールの `lines script on` の間だけ出す。
//   rm::Debug::ScreenText({10, 10}, "速さ " + std::to_string(speed));   // ゲームの画面の左上から (DIP)
//   rm::Debug::Text(pos, "HP 3", {1, 0.4f, 0.4f, 1}, 16, 2.0f);         // 物の上に (RM3D.h / RM2D.h)。16 DIP で 2 秒間
namespace Debug {
namespace detail {
inline const RmDebugTextApi* ApiText() {
    static const RmDebugTextApi* api = Part<RmDebugTextApi>(RM_PART_DEBUG_TEXT, RM_PART_DEBUG_TEXT_VERSION);
    return api;
}
inline void Text(int32_t where, float x, float y, float z, std::string_view text, Color color, float size, float seconds) {
    const RmDebugTextApi* t = ApiText();
    if (!t) return;
    const std::string s(text);
    const float at[3] = {x, y, z}, c[4] = {color.r, color.g, color.b, color.a};
    t->text(Api()->ctx, where, at, s.c_str(), c, size, seconds);
}
}  // namespace detail

// ゲームの画面の `at` (DIP、左上が (0, 0)、y は下向き) を左上にして文字を出す。`size`: 文字の大きさ (DIP)。
// `seconds` 秒間 (0: このフレームだけ)。
inline void ScreenText(Vec2 at, std::string_view text, Color color = {}, float size = 14, float seconds = 0) {
    detail::Text(RM_DEBUG_TEXT_SCREEN, at.x, at.y, 0, text, color, size, seconds);
}
}  // namespace Debug

// ゲーム設定の グローバル変数 にある変数を、名前で。エンジンが一覧からヘッダー
// (RmGlobals.h。このファイルの最後で include される) を書くので、スクリプトはこう書ける
//
//   Global::score += 10;                 // 一覧の int
//   if (Global::cleared) ...             // bool
//   Global::playerName = "A";            // std::string
//
// (Visual Studio が名前を補完する)。GlobalVar<int>("score") は、自分で付けた名前での同じもの。
// 値はシーンを切り替えても残る。Play のたびに 初めの値 からやり直す。
template <class T>
struct GlobalVar {
    const char* name;
    constexpr explicit GlobalVar(const char* n) : name(n) {}

    T Get() const {
        T v{};
        if (const RmGlobalsApi* t = Table()) {
            if constexpr (std::is_same_v<T, std::string>) {
                char buf[256];
                const uint64_t n = t->getString(Api()->ctx, name, buf, sizeof(buf));
                if (n < sizeof(buf)) return std::string(buf, static_cast<size_t>(n));
                v.assign(static_cast<size_t>(n) + 1, '\0');
                t->getString(Api()->ctx, name, v.data(), n + 1);
                v.resize(static_cast<size_t>(n));
            } else if constexpr (std::is_same_v<T, bool>) {
                int32_t b = 0;
                t->get(Api()->ctx, name, RmField_Bool, &b);
                v = b != 0;
            } else {
                t->get(Api()->ctx, name, Kind(), &v);
            }
        }
        return v;
    }
    void Set(const T& v) const {
        const RmGlobalsApi* t = Table();
        if (!t) return;
        if constexpr (std::is_same_v<T, std::string>) {
            t->setString(Api()->ctx, name, v.data(), v.size());
        } else if constexpr (std::is_same_v<T, bool>) {
            const int32_t b = v ? 1 : 0;
            t->set(Api()->ctx, name, RmField_Bool, &b);
        } else {
            t->set(Api()->ctx, name, Kind(), &v);
        }
    }
    operator T() const { return Get(); }
    const GlobalVar& operator=(const T& v) const {
        Set(v);
        return *this;
    }
    // 数値 (と、文字への +=)。
    const GlobalVar& operator+=(const T& d) const requires(std::is_arithmetic_v<T> || std::is_same_v<T, std::string>) {
        Set(Get() + d);
        return *this;
    }
    const GlobalVar& operator-=(const T& d) const requires std::is_arithmetic_v<T> {
        Set(Get() - d);
        return *this;
    }
    const GlobalVar& operator*=(const T& d) const requires std::is_arithmetic_v<T> {
        Set(Get() * d);
        return *this;
    }
    const GlobalVar& operator/=(const T& d) const requires std::is_arithmetic_v<T> {
        Set(Get() / d);
        return *this;
    }
    const GlobalVar& operator++() const requires(std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
        Set(Get() + 1);
        return *this;
    }
    T operator++(int) const requires(std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
        const T old = Get();
        Set(old + 1);
        return old;
    }
    const GlobalVar& operator--() const requires(std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
        Set(Get() - 1);
        return *this;
    }
    T operator--(int) const requires(std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
        const T old = Get();
        Set(old - 1);
        return old;
    }

private:
    static const RmGlobalsApi* Table() { return Part<RmGlobalsApi>(RM_PART_GLOBALS, RM_PART_GLOBALS_VERSION); }
    static constexpr uint32_t Kind() {
        if constexpr (std::is_same_v<T, int>) return RmField_Int;
        else if constexpr (std::is_same_v<T, float>) return RmField_Float;
        else if constexpr (std::is_same_v<T, Vec2>) return RmField_Vec2;
        else if constexpr (std::is_same_v<T, Vec3>) return RmField_Vec3;
        else static_assert(sizeof(T) == 0, "GlobalVar は bool / int / float / std::string / rm::Vec2 / rm::Vec3 だけです");
    }
};

// ゲームの保存: すべてのグローバル変数を、スロット (番号、または名前: "auto") に、プレイヤーの PC の
// ファイルとして書く (エディターの Play: <project>/Library/Saves、ゲーム: %LOCALAPPDATA%\<exe>\Saves)。
// Read は、保存した値をグローバル変数に戻す。false: できなかった (コンソールに知らせる)。
//
// 世界のセーブ: WriteWorld はグローバル変数に加えて、部品「セーブする」を付けた物の位置・有効・部品の値
// (ゲームの中で Spawn した物も、消した物も) と今のシーンを同じスロットに書く。ReadWorld はグローバル
// 変数をすぐ戻し、世界はこのフレームの後で戻す: セーブしたシーンを読み直して (Game::LoadScene と同じ。
// スクリプトは EndPlay → 読み直した物で BeginPlay)、その上にセーブの状態を当てる。
//   if (rm::Input::Pressed("Save")) rm::Save::WriteWorld(1);
//   if (rm::Input::Pressed("Load") && rm::Save::HasWorld(1)) rm::Save::ReadWorld(1);
// Write (グローバル変数だけ) は、スロットの世界を変えない。
namespace Save {
namespace detail {
inline const RmSaveApi* Table() { return Part<RmSaveApi>(RM_PART_SAVE, RM_PART_SAVE_VERSION); }
inline const RmSaveApi2* Table2() { return Part<RmSaveApi2>(RM_PART_SAVE, RM_PART_SAVE_VERSION2); }
inline std::string Slot(int slot) { return std::to_string(slot); }
}  // namespace detail
inline bool Write(const char* slot) {
    const RmSaveApi* t = detail::Table();
    return t && t->write(Api()->ctx, slot) != 0;
}
inline bool Read(const char* slot) {
    const RmSaveApi* t = detail::Table();
    return t && t->read(Api()->ctx, slot) != 0;
}
inline bool Exists(const char* slot) {
    const RmSaveApi* t = detail::Table();
    return t && t->exists(Api()->ctx, slot) != 0;
}
inline bool Delete(const char* slot) {
    const RmSaveApi* t = detail::Table();
    return t && t->remove(Api()->ctx, slot) != 0;
}
inline bool WriteWorld(const char* slot) {
    const RmSaveApi2* t = detail::Table2();
    return t && t->writeWorld(Api()->ctx, slot) != 0;
}
inline bool ReadWorld(const char* slot) {
    const RmSaveApi2* t = detail::Table2();
    return t && t->readWorld(Api()->ctx, slot) != 0;
}
inline bool HasWorld(const char* slot) {
    const RmSaveApi2* t = detail::Table2();
    return t && t->hasWorld(Api()->ctx, slot) != 0;
}
inline bool Write(int slot = 0) { return Write(detail::Slot(slot).c_str()); }
inline bool Read(int slot = 0) { return Read(detail::Slot(slot).c_str()); }
inline bool Exists(int slot = 0) { return Exists(detail::Slot(slot).c_str()); }
inline bool Delete(int slot = 0) { return Delete(detail::Slot(slot).c_str()); }
inline bool WriteWorld(int slot = 0) { return WriteWorld(detail::Slot(slot).c_str()); }
inline bool ReadWorld(int slot = 0) { return ReadWorld(detail::Slot(slot).c_str()); }
inline bool HasWorld(int slot = 0) { return HasWorld(detail::Slot(slot).c_str()); }
}  // namespace Save

// --- リプレイ (エディターの「ゲーム > 記録して Play」「リプレイを再生…」) ----------------------------------------
// 記録した入力で同じ動きをもう一度動かしている間は IsReplaying が true (セーブを書かない、「REPLAY」と出す …)。
// 書き出したゲームでは、どれもいつも false。同じ動きにするため、乱数は rm::Random を使い、時間は rm::DeltaTime /
// rm::Time を使う (本当の時計・ほかの乱数・PC ごとに違うファイルを使うと、再生がずれる: コンソールに出る)。
namespace Replay {
namespace detail {
inline int State() {
    const RmReplayApi* t = Part<RmReplayApi>(RM_PART_REPLAY, RM_PART_REPLAY_VERSION);
    return t ? t->state(Api()->ctx) : 0;
}
}  // namespace detail
inline bool IsRecording() { return detail::State() == 1; }
inline bool IsReplaying() { return detail::State() == 2; }
}  // namespace Replay

// --- ゴースト (タイムアタックの前の走り) -------------------------------------------------------------------------------
// 物の世界での位置・回転・大きさを 1 秒に 30 回記録し、別の物をその道で動かす (間はなめらかにつなぐ)。名前は英字・数字・
// _・- だけ (セーブと同じフォルダの ghost_<名前>.json)。部品「ゴースト」(記録する / 再生する) を付けるだけでも動く。
//   void Runner::BeginPlay(rm::Entity self) { rm::Ghost::Record(self); }
//   void Runner::OnTriggerEnter(rm::Entity self, rm::Entity goal) {       // ゴール
//       if (rm::Time() < best) rm::Ghost::Save(self, "best");             // 速かったら残す
//   }
//   void GhostCar::BeginPlay(rm::Entity self) { rm::Ghost::Play(self, "best"); }   // 半透明の車に付ける
// false: できなかった (名前が使えない・記録が無い …。理由はコンソールに)。
namespace Ghost {
namespace detail {
inline const RmGhostApi* Table() { return Part<RmGhostApi>(RM_PART_GHOST, RM_PART_GHOST_VERSION); }
}  // namespace detail
// `e` の記録を最初から始める (前の記録は捨てる)。
inline bool Record(Entity e) {
    const RmGhostApi* t = detail::Table();
    return t && t->record(Api()->ctx, e.id) != 0;
}
// `e` の今までの記録を `name` に書く (記録は続く)。
inline bool Save(Entity e, const std::string& name) {
    const RmGhostApi* t = detail::Table();
    return t && t->save(Api()->ctx, e.id, name.c_str()) != 0;
}
// `name` の記録で `e` を最初から動かす (終わったら最後の所で止まる)。
inline bool Play(Entity e, const std::string& name) {
    const RmGhostApi* t = detail::Table();
    return t && t->play(Api()->ctx, e.id, name.c_str()) != 0;
}
// `e` の記録と再生をやめる。
inline void Stop(Entity e) {
    if (const RmGhostApi* t = detail::Table()) t->stop(Api()->ctx, e.id);
}
inline bool IsPlaying(Entity e) {
    const RmGhostApi* t = detail::Table();
    return t && t->playing(Api()->ctx, e.id) != 0;
}
inline bool IsRecording(Entity e) {
    const RmGhostApi* t = detail::Table();
    return t && t->recording(Api()->ctx, e.id) != 0;
}
inline bool Exists(const std::string& name) {
    const RmGhostApi* t = detail::Table();
    return t && t->exists(Api()->ctx, name.c_str()) != 0;
}
inline bool Delete(const std::string& name) {
    const RmGhostApi* t = detail::Table();
    return t && t->remove(Api()->ctx, name.c_str()) != 0;
}
// 記録の長さ (秒)。無い: 0。
inline float Length(const std::string& name) {
    const RmGhostApi* t = detail::Table();
    return t ? t->length(Api()->ctx, name.c_str()) : 0.0f;
}
}  // namespace Ghost

// --- チェックポイント (やられたら最後に通った所へ) -------------------------------------------------------------------------
// 部品「チェックポイント」の箱に、そのタグの物 (既定 "Player") が入ると、そこが戻る場所になる (OnEvent("CheckpointReached") が
// チェックポイントと通った物に届く)。戻すとき、欄「やられたときの世界」が「通った時に戻す」なら、通った時のグローバル変数と
// 世界 (「セーブする」を付けた物) を読み直してから置く (OnEvent("Respawned") が戻した物に届く)。
//   void Player::OnTriggerEnter(rm::Entity self, rm::Entity other) {
//       if (other.Tag() == "Spike") rm::Checkpoint::Respawn(self);   // 速さは戻さないので、要るなら rm::Physics::SetVelocity も
//   }
namespace Checkpoint {
namespace detail {
inline const RmCheckpointApi* Table() { return Part<RmCheckpointApi>(RM_PART_CHECKPOINT, RM_PART_CHECKPOINT_VERSION); }
}  // namespace detail
// `e` を最後に通ったチェックポイントへ戻す。false: まだ通っていない・切り替えの途中。
inline bool Respawn(Entity e) {
    const RmCheckpointApi* t = detail::Table();
    return t && t->respawn(Api()->ctx, e.id) != 0;
}
// 戻る場所があるか (どこかのチェックポイントを通ったか)。
inline bool Reached() {
    const RmCheckpointApi* t = detail::Table();
    return t && t->reached(Api()->ctx) != 0;
}
// 今のシーンの戻る場所のチェックポイント (無い・別のシーン: 無効な Entity)。
inline Entity Current() {
    const RmCheckpointApi* t = detail::Table();
    return Entity{t ? t->current(Api()->ctx) : 0};
}
// 戻る場所を忘れる (最初から遊び直すとき)。
inline void Clear() {
    if (const RmCheckpointApi* t = detail::Table()) t->clear(Api()->ctx);
}
}  // namespace Checkpoint

// --- フォトモード (時間を止めて自由なカメラで撮る) ---------------------------------------------------------------------------
// ゲームの設定の「フォトモード」の「使う」をオンにすると、開くキー (既定 P・パッドのセレクト) で入る。入っている間は時間が止まり、
// カメラを決まったキーで動かす (移動 WASD・上下 Q / E・見回す 右ドラッグ・寄る ホイール・撮る Space・UI を隠す H・戻る Esc。パッドは
// 左スティック・右スティック・LB / RB・LT / RT・A・Y・B)。入る / 出る / 撮ると OnEvent("PhotoModeEntered" / "PhotoModeExited" /
// "PhotoTaken" (text = 書いたファイル)) が全部の物に届く。見た目の値 (Set) はフォトモードの画面 (ゲーム UI) から変える:
//   void ExposureSlider::OnEvent(rm::Entity self, const rm::Event& e) {      // スライダー (UI) に付ける (RMUI.h)
//       if (e.Is("UIChanged")) rm::Photo::Set(rm::PhotoValue::Exposure, static_cast<float>(e.number));
//   }
enum class PhotoValue : int {
    Zoom = RM_PHOTO_ZOOM,
    Exposure = RM_PHOTO_EXPOSURE,
    Focus = RM_PHOTO_FOCUS,
    Blur = RM_PHOTO_BLUR,
    Contrast = RM_PHOTO_CONTRAST,
    Saturation = RM_PHOTO_SATURATION,
    Temperature = RM_PHOTO_TEMPERATURE,
    Vignette = RM_PHOTO_VIGNETTE,
    Filter = RM_PHOTO_FILTER,
};
namespace Photo {
namespace detail {
inline const RmPhotoApi* Table() { return Part<RmPhotoApi>(RM_PART_PHOTO, RM_PART_PHOTO_VERSION); }
}  // namespace detail
inline bool Active() {
    const RmPhotoApi* t = detail::Table();
    return t && t->active(Api()->ctx) != 0;
}
// 入る。false: ゲームの設定で「使う」がオフ・カメラが無い。
inline bool Enter() {
    const RmPhotoApi* t = detail::Table();
    return t && t->enter(Api()->ctx) != 0;
}
inline void Exit() {
    if (const RmPhotoApi* t = detail::Table()) t->exit(Api()->ctx);
}
// 次に描いた絵 (ゲーム UI を除く) を PNG に (フォトモードでなくてもよい)。
inline bool Take() {
    const RmPhotoApi* t = detail::Table();
    return t && t->take(Api()->ctx) != 0;
}
inline void SetUiHidden(bool hidden) {
    if (const RmPhotoApi* t = detail::Table()) t->setUiHidden(Api()->ctx, hidden ? 1 : 0);
}
inline bool UiHidden() {
    const RmPhotoApi* t = detail::Table();
    return t && t->uiHidden(Api()->ctx) != 0;
}
// 見た目の値 (入っている間だけ効き、出ると元に戻る)。
inline void Set(PhotoValue which, float value) {
    if (const RmPhotoApi* t = detail::Table()) t->setValue(Api()->ctx, static_cast<int>(which), value);
}
inline float Get(PhotoValue which) {
    const RmPhotoApi* t = detail::Table();
    return t ? t->value(Api()->ctx, static_cast<int>(which)) : 0.0f;
}
// 値を全部最初に。
inline void Reset() {
    if (const RmPhotoApi* t = detail::Table()) t->reset(Api()->ctx);
}
}  // namespace Photo

// --- データのアセット (.rmdata) ------------------------------------------------------------------------------------------
// スクリプトで書いた RM_STRUCT の型の値を、アセットとして置いたもの (アイテムの表・敵の強さ・会話の設定 …)。アセットのパネルの
// 「作成 ▸ データ ▸ (型)」で作り、インスペクターで値を書く。読むだけ (Play の間、同じ値を指す)。
//   RM_STRUCT(Label="アイテム") struct Item { RM_PROPERTY(Edit) std::string name; RM_PROPERTY(Edit) int price = 0; };
//   RM_SCRIPT() struct Shop { RM_PROPERTY(Edit) rm::DataRef<Item> sale; };
//   if (const Item* it = sale.Get()) rm::Log::Info(it->name);
//   for (const Item* it : rm::Data::All<Item>()) total += it->price;   // その型のデータ全部 (ファイルの名前の順)
//   const Item* sword = rm::Data::Find<Item>("Sword");                // ファイルの名前 (Sword.rmdata) で
namespace Data {
namespace detail {
inline const RmDataApi* Table() { return Part<RmDataApi>(RM_PART_DATA, RM_PART_DATA_VERSION); }
}  // namespace detail
template <class T>
const T* Get(const DataRef<T>& ref) {
    const RmDataApi* t = detail::Table();
    if (!t || ref.Empty()) return nullptr;
    static const std::string type = rm::detail::TypeName<T>();
    return static_cast<const T*>(t->get(Api()->ctx, ref.guid, type.c_str()));
}
template <class T>
std::vector<const T*> All() {
    std::vector<const T*> out;
    const RmDataApi* t = detail::Table();
    if (!t) return out;
    static const std::string type = rm::detail::TypeName<T>();
    const uint32_t n = t->count(Api()->ctx, type.c_str());
    for (uint32_t i = 0; i < n; ++i) {
        if (const void* v = t->at(Api()->ctx, type.c_str(), i)) out.push_back(static_cast<const T*>(v));
    }
    return out;
}
template <class T>
const T* Find(std::string_view name) {
    const RmDataApi* t = detail::Table();
    if (!t) return nullptr;
    static const std::string type = rm::detail::TypeName<T>();
    const std::string n(name);
    return static_cast<const T*>(t->find(Api()->ctx, type.c_str(), n.c_str()));
}
// 値のファイルの名前 (.rmdata を除く)。知らない値: ""。
template <class T>
std::string NameOf(const T* value) {
    const RmDataApi* t = detail::Table();
    if (!t || !value) return {};
    char buf[256];
    const uint32_t n = t->name(Api()->ctx, value, buf, sizeof(buf));
    if (n < sizeof(buf)) return std::string(buf, n);
    std::string s(n + 1, '\0');
    t->name(Api()->ctx, value, s.data(), n + 1);
    s.resize(n);
    return s;
}
}  // namespace Data
template <class T>
const T* DataRef<T>::Get() const {
    return Data::Get(*this);
}

namespace detail {
// rmgen の検査用: 集成体のメンバーの数。
struct AnyField {
    template <class U>
    constexpr operator U&() const noexcept;
};
template <class T, class... A>
constexpr size_t CountFields() {
    if constexpr (requires { T{A{}..., AnyField{}}; }) {
        return CountFields<T, A..., AnyField>();
    } else {
        return sizeof...(A);
    }
}
}  // namespace detail

}  // namespace rm

// ゲームのグローバル変数を Global::<name> として (エンジンが、ゲーム設定の グローバル変数 から
// Library/Scripts/Globals/RmGlobals.h に書く - スクリプトのビルドのたびに先に)。
#if __has_include("RmGlobals.h")
#include "RmGlobals.h"
#endif

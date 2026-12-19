/* RM Engine - エンジンとゲームのスクリプト (DLL) の境目。素の C: 越えるのは数、素の struct、
 * UTF-8 の `const char*`、関数ポインターだけ - std::string も仮想関数も越えない
 * (設計: TestEngine docs/NewEngineBluePrint.md 6 / 6-b)。
 *
 *   エンジン (エディターか書き出したゲーム)                   スクリプトの DLL (Scripts_0007.dll)
 *     LoadLibrary -> GetProcAddress("RmModuleInit")
 *     RmModuleInit(&api, RM_ABI_VERSION)  ───────────────▶  版を確かめ、&api を持っておく
 *                                         ◀───────────────  持っているスクリプト (RmModule) を返す
 *     毎フレーム: 全スクリプトのフック (BeginPlay / Tick / EndPlay) を関数ポインターで呼ぶ
 *     スクリプトは api->core (とプラグインの部品: api->part(...)) を通して呼び返す
 *
 * エンジンはスクリプトの std::string に直接は触らない: DLL は自分の C ランタイムを持つ (DLL は /MD、
 * エンジンは /MT のことがある) ので、文字列は DLL 自身の 2 つの関数 (RmModule::stringGet /
 * stringSet) を通して読み書きする。片側で確保して反対側で解放するものは、ほかにない。
 *
 * このファイルは自分では取り込まない: RM.h が取り込む。ここを変えたら RM_ABI_VERSION を上げる
 * (ABI 7: RmScriptDesc::onEvent。下の部品 - 時間・コルーチン・イベント・エンティティ・マウス・入力 2。
 *  ABI 8: RmScriptDesc::onCollisionExit / onFixedUpdate)。 */
#pragma once

#include <stdint.h>

#define RM_ABI_VERSION 8u

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t RmEntityId; /* 0 = なし */

/* スクリプトが持てるフィールドの種類 (RM_PROPERTY)。 */
enum RmFieldType {
    RmField_Bool = 0,
    RmField_Int = 1,
    RmField_Float = 2,
    RmField_String = 3, /* std::string */
    RmField_Vec2 = 4,
    RmField_Vec3 = 5,
    RmField_Color = 6,
    RmField_EntityRef = 7,
    /* ABI 4 */
    RmField_Enum = 8,   /* RM_ENUM の enum class (RmFieldDesc::enumDesc) */
    RmField_Struct = 9, /* RM_STRUCT の struct (RmFieldDesc::structDesc) */
    RmField_List = 10,  /* 上のどれかの std::vector (RmFieldDesc::list。要素の enumDesc /
                           structDesc / assetKinds がフィールドのもの) */
    RmField_Asset = 11  /* rm::PrefabRef / rm::ImageRef / rm::ModelRef / rm::SoundRef / rm::DialogRef / rm::TimelineRef: char guid[RM_ASSET_ID_SIZE]
                           (16 進 32 桁。"" = なし) - ただのバイト列で、エンジンが読み書きする */
};

#define RM_ASSET_ID_SIZE 40

enum RmFieldFlags {
    RmFieldFlag_Edit = 1,      /* インスペクターに出す */
    RmFieldFlag_ReadOnly = 2,
    RmFieldFlag_Transient = 4, /* RM_TRANSIENT: 保存しない・出さない */
    RmFieldFlag_HasMin = 8,
    RmFieldFlag_HasMax = 16,
    RmFieldFlag_HasStep = 32
};

typedef struct RmFieldDesc {
    const char* name; /* C++ の名前 = シーンファイルのキー */
    uint32_t type;    /* RmFieldType */
    uint32_t flags;   /* RmFieldFlags */
    void* (*access)(void* self);
    const char* label; /* UTF-8。null もある */
    const char* tooltip;
    double min, max, step;
    int32_t line; /* ヘッダーにある */
    /* ABI 4: 上の種類が必要とするもの (ほかは null) */
    const struct RmEnumDesc* enumDesc;
    const struct RmStructDesc* structDesc;
    const struct RmListDesc* list;
    const char* assetKinds; /* RmField_Asset: "image" / "model" / "audio" / ".rmprefab" (core/asset の種類、または拡張子) */
} RmFieldDesc;

typedef struct RmEnumItem {
    const char* name;  /* ファイルに保存する */
    const char* label; /* 画面に出す。null: 名前 */
    int64_t value;
} RmEnumItem;

typedef struct RmEnumDesc {
    const char* name; /* C++ の名前 */
    const RmEnumItem* items;
    uint32_t itemCount;
    int64_t (*get)(const void* p);
    void (*set)(void* p, int64_t v);
} RmEnumDesc;

/* スクリプトの中の RM_STRUCT (値: フックはない)。 */
typedef struct RmStructDesc {
    const char* name;
    const char* label;
    uint64_t size, align;
    const struct RmFieldDesc* fields;
    uint32_t fieldCount;
    void (*construct)(void* p);
    void (*destruct)(void* p);
    void (*copy)(void* dst, const void* src);
} RmStructDesc;

/* std::vector のフィールド。DLL が扱う (メモリは DLL の C ランタイムのもの)。 */
typedef struct RmListDesc {
    uint32_t element; /* 要素の RmFieldType (RmField_List にはならない) */
    uint32_t reserved;
    uint64_t (*size)(const void* vec);
    void (*resize)(void* vec, uint64_t n);
    void* (*at)(void* vec, uint64_t i);
} RmListDesc;

typedef struct RmScriptDesc {
    const char* name;   /* C++ の名前 ("Mover"、"game::Mover") = シーンが保存するもの */
    const char* label;  /* RM_SCRIPT(Label="...") か名前 */
    const char* header; /* 宣言されているヘッダー (メッセージ用) */
    uint64_t size, align;
    const RmFieldDesc* fields;
    uint32_t fieldCount;
    void (*construct)(void* p); /* メンバーの既定値で placement new する */
    void (*destruct)(void* p);
    void (*copy)(void* dst, const void* src);
    /* スクリプトにそのフックがないときは null */
    void (*beginPlay)(void* self, RmEntityId self_entity);
    void (*tick)(void* self, RmEntityId self_entity, float dt);
    void (*endPlay)(void* self, RmEntityId self_entity);
    /* ABI 4: ゲームの Play 中にスクリプトを作り直した後 (値は名前で引き継ぐ。
       BeginPlay はもう一度は呼ばない)。スクリプトにないときは null。 */
    void (*onReloaded)(void* self, RmEntityId self_entity);
    /* ABI 5: 物理が知らせること (RMPhysics.h)。`other` は相手のエンティティ。スクリプトにフックが
       ないときは null。そのフレームの固定ステップのあと、開始済みのスクリプトにだけ呼ぶ。 */
    void (*onHit)(void* self, RmEntityId self_entity, RmEntityId other);          /* 触れ始めた (トリガーではない) */
    void (*onTriggerEnter)(void* self, RmEntityId self_entity, RmEntityId other); /* どちらかがトリガー */
    void (*onTriggerExit)(void* self, RmEntityId self_entity, RmEntityId other);
    /* ABI 6: エンティティのゲーム UI のボタンが押された (RMUI.h: マウス、またはフォーカス中のものへの 決定)。
       そのフレームのシステムのあと、開始済みのスクリプトにだけ呼ぶ。スクリプトにないときは null。 */
    void (*onClick)(void* self, RmEntityId self_entity);
    /* ABI 7: rm::Events (RM.h) が送ったイベントがエンティティに届いた。そのフレームの Tick のあと
       (システム / サービスのフックのあとでもある)、開始済みのスクリプトにだけ呼ぶ。スクリプトにないときは null。 */
    void (*onEvent)(void* self, RmEntityId self_entity, const struct RmEvent* event);
    /* ABI 8: 物理 (RMPhysics.h)。触れていた物から離れた (OnHit の対。トリガーではない)。そのフレームの固定ステップの
       あと、開始済みのスクリプトにだけ呼ぶ。スクリプトにないときは null。 */
    void (*onCollisionExit)(void* self, RmEntityId self_entity, RmEntityId other);
    /* ABI 8: 固定の刻みごと (1 フレームに 0 回以上)、物理が進む直前に。dt = 固定の刻みの秒数。開始済みのスクリプトにだけ
       呼ぶ。スクリプトにないときは null。 */
    void (*onFixedUpdate)(void* self, RmEntityId self_entity, float dt);
} RmScriptDesc;

/* イベント (ABI 7): 名前、送った者 (0: エンジン / 誰でもない)、運んでくるもの。文字列はフックが
   戻るまで生きている (残したいものはコピーする)。 */
typedef struct RmEvent {
    const char* name;   /* UTF-8 */
    RmEntityId sender;  /* 送ったスクリプトのエンティティ (0: なし) */
    double number;
    const char* text;   /* UTF-8。null にはならない (ないときは "") */
    RmEntityId entity;  /* 運んでくるエンティティ (0: なし) */
} RmEvent;

/* フックの番号 (システムはこの番号で頼む: game_production::HookCall::hook)。 */
enum RmHook {
    RM_HOOK_BEGIN_PLAY = 0,
    RM_HOOK_TICK = 1,
    RM_HOOK_END_PLAY = 2,
    RM_HOOK_RELOADED = 3,
    RM_HOOK_HIT = 4,
    RM_HOOK_TRIGGER_ENTER = 5,
    RM_HOOK_TRIGGER_EXIT = 6,
    RM_HOOK_CLICK = 7, /* ABI 6 */
    RM_HOOK_EVENT = 8, /* ABI 7 (RmEvent を付けて呼ぶ) */
    RM_HOOK_COLLISION_EXIT = 9, /* ABI 8 */
    RM_HOOK_FIXED_UPDATE = 10   /* ABI 8 (dt = 固定の刻み) */
};

enum RmModuleFlags {
    RmModuleFlag_Debug = 1 /* Debug で作った (Debug の C ランタイム): Debug のエンジンだけが受け取る */
};

typedef struct RmModule {
    uint32_t abi;   /* DLL を作ったときの RM_ABI_VERSION */
    uint32_t flags; /* RmModuleFlags */
    uint32_t scriptCount;
    const RmScriptDesc* scripts;
    /* スクリプトの std::string フィールド (RmFieldDesc::access が渡すポインター) を、DLL 自身が扱う:
       get は入る分を buf にコピーし (0 で終わる)、全体の長さをバイトで返す。 */
    uint64_t (*stringGet)(const void* field, char* buf, uint64_t cap);
    void (*stringSet)(void* field, const char* utf8, uint64_t len);
} RmModule;

/* どのエンジンも渡すもの (ゲーム制作の部品)。`ctx` はエンジンのもの: そのまま返すこと。 */
typedef struct RmCoreApi {
    void (*log)(void* ctx, int level, const char* utf8); /* 0 = 情報、1 = 警告、2 = エラー */
    float (*deltaTime)(void* ctx);                       /* このフレームの秒数 */
    double (*time)(void* ctx);                           /* Play してからの秒数 */
    RmEntityId (*findByName)(void* ctx, const char* utf8);
    int (*exists)(void* ctx, RmEntityId e);
    int (*isActive)(void* ctx, RmEntityId e);
    void (*setActive)(void* ctx, RmEntityId e, int active);
    /* 名前 (UTF-8、0 で終わる、cap で切る) をコピーし、全体の長さをバイトで返す。 */
    uint32_t (*getName)(void* ctx, RmEntityId e, char* buf, uint32_t cap);
    RmEntityId (*parent)(void* ctx, RmEntityId e);
    /* キーは Windows の仮想キーコードで (VK_LEFT = 0x25、'A' = 0x41 ...)。 */
    int (*keyDown)(void* ctx, int vk);
    int (*keyPressed)(void* ctx, int vk);  /* このフレームに押された */
    int (*keyReleased)(void* ctx, int vk); /* このフレームに離された */
    RmEntityId (*camera)(void* ctx);       /* ゲームが見るカメラ */
    void (*setCamera)(void* ctx, RmEntityId e);
    /* エンティティの `typeName` (RmScriptDesc::name) 型の n 番目のスクリプト。null: ない。 */
    void* (*getScript)(void* ctx, RmEntityId e, const char* typeName, uint32_t nth);
    /* シーン (ABI 3)。ゲームのシーンは、ゲームの設定の一覧にある順のもの。シーンの名前は
       .rmscene を除いたファイル名。loadScene / loadSceneAt はこのフレームの終わりに切り替えを頼む
       (このシーンの EndPlay、新しいシーンの読み込み、その BeginPlay): 1 = 頼んだ、0 = そんなシーンはない (知らせる)。
       演出はゲームの設定の既定 (演出つきは RmGameApi2)。切り替えの途中に頼まれたものは捨てて 0 (知らせる)。 */
    int (*loadScene)(void* ctx, const char* nameUtf8);
    int (*loadSceneAt)(void* ctx, int32_t index);
    /* 今動いているシーン: その名前 (getName と同じようにコピーし、全体の長さを返す)、一覧での
       位置 (-1: 一覧にない)、一覧にいくつあるか。 */
    uint32_t (*sceneName)(void* ctx, char* buf, uint32_t cap);
    int32_t (*sceneIndex)(void* ctx);
    int32_t (*sceneCount)(void* ctx);
    /* エンティティと部品 (ABI 4)。spawn / spawnPrefab はエンティティをすぐに作り (`parent` の下に。
       0: いちばん上)、それを返す。スクリプトは次のフレームに始まる (最初の Tick の前に BeginPlay)。
       destroy / removeComponent はこのフレームの終わりに効く: 先に EndPlay、エンティティの
       子もいっしょに。なくなったものの id は二度と使わない (exists() は 0 を返す)。 */
    RmEntityId (*spawn)(void* ctx, const char* nameUtf8, RmEntityId parent);
    RmEntityId (*spawnPrefab)(void* ctx, const char* assetId, RmEntityId parent); /* 0: ゲームの Prefab ではない (知らせる) */
    void (*destroy)(void* ctx, RmEntityId e);
    /* 型の名前による部品 (スクリプトの RmScriptDesc::name、またはエンジンのもの。例:
       "rm::space3d::Transform"): 既定値で足して返す (2 つ持てないものは、すでにあるもの)。
       null: そんな型 / そんなエンティティはない。 */
    void* (*addComponent)(void* ctx, RmEntityId e, const char* typeName);
    int (*removeComponent)(void* ctx, RmEntityId e, const char* typeName, uint32_t nth); /* 1: 消える */
    uint32_t (*countComponents)(void* ctx, RmEntityId e, const char* typeName);
} RmCoreApi;

typedef struct RmApi {
    uint32_t abi; /* エンジンの RM_ABI_VERSION */
    uint32_t reserved;
    void* ctx;
    const RmCoreApi* core;
    /* プラグインの API の部品を、名前と版で (RM3D.h: 3D の Transform ...)。そのプラグインが
       このエンジン / ゲームにないときは null。 */
    const void* (*part)(void* ctx, const char* name, uint32_t version);
} RmApi;

/* --- ゲーム制作の部品 (RmApi::part に名前で頼む。プラグインのものと同じ) -------------
 * 部品には自分の版がある: 足しても RmCoreApi も RM_ABI_VERSION も変わらず、それがない
 * エンジンは null を返す (RM.h は「なし」と答える)。部品を変えたら、その部品の版を新しくする。 */

/* 動作の名前による入力 (ゲームの設定の 入力): "rm_engine.game_production.input"、版 1。 */
#define RM_PART_INPUT "rm_engine.game_production.input"
#define RM_PART_INPUT_VERSION 1u
typedef struct RmInputApi {
    int (*down)(void* ctx, const char* action);     /* いま押している */
    int (*pressed)(void* ctx, const char* action);  /* このフレームに押された */
    int (*released)(void* ctx, const char* action); /* このフレームに離された */
    float (*axis)(void* ctx, const char* action);   /* -1..1 */
} RmInputApi;

/* 入力、版 2: 同じものをプレイヤーごとに、そしてプレイヤーが変えられるもの。`player`: -1 = みんな
 * (全部のゲームパッド、キーボード、マウス - 版 1 と同じ)、0..3 = そのプレイヤー: その番号のゲームパッドと、
 * ゲームの設定の キーボードとマウスのプレイヤー がその人のときのキーボードとマウス。
 * 割り当てはそのプレイヤーのもの: スクリプトが変える (setBinding ...) までは、ゲームの設定の 入力。
 * saveBindings はそれをプレイヤーの PC に書き (セーブの隣の input.json)、loadBindings は
 * 読み戻す (ゲームは始まるときに自分でやる)。 */
#define RM_PART_INPUT_VERSION2 2u
typedef struct RmInputApi2 {
    int (*down)(void* ctx, const char* action, int32_t player);
    int (*pressed)(void* ctx, const char* action, int32_t player);
    int (*released)(void* ctx, const char* action, int32_t player);
    float (*axis)(void* ctx, const char* action, int32_t player);
    int (*padConnected)(void* ctx, int32_t player);
    /* プレイヤーのパッドを震わせる: low = 左 (重い) モーター、high = 右 (軽い) モーター、0..1。 */
    void (*vibrate)(void* ctx, int32_t player, float low, float high, float seconds);
    uint32_t (*bindingCount)(void* ctx, const char* action);
    /* control: ゲームの設定の InputControl の値 (キーの仮想キーコード、パッドの 0x100 + ...)。 */
    int (*binding)(void* ctx, const char* action, uint32_t index, int32_t* control, float* scale);
    int (*setBinding)(void* ctx, const char* action, uint32_t index, int32_t control, float scale); /* index == count: 足す */
    int (*removeBinding)(void* ctx, const char* action, uint32_t index);
    void (*resetBindings)(void* ctx); /* ゲームの設定のものに戻す */
    int (*saveBindings)(void* ctx);
    int (*loadBindings)(void* ctx);
    /* `player` についてこのフレームに押されたもの (キー、マウスのボタン、パッドのボタン、半分まで
       倒したスティックやトリガー): その control と、*direction 1 / -1 (左に倒したスティック: -1)。0: なし。
       「ジャンプのキーを押してください」のため。 */
    int32_t (*anyPressed)(void* ctx, int32_t player, float* direction);
    /* control の名前 ("Space"、"A"、"PadA"、"MouseLeft" ...)。getName と同じようにコピーする。 */
    uint32_t (*controlName)(void* ctx, int32_t control, char* buf, uint32_t cap);
} RmInputApi2;

/* 入力、版 3: 版 2 のすべて (先頭に同じ並びで) と、パッドの種類・ボタンの表示・プレイヤーとパッドの
 * 付け替え。パッドの種類: 0 なし、1 Xbox、2 PlayStation、3 Switch、4 ほかのパッド。 */
#define RM_PART_INPUT_VERSION3 3u
typedef struct RmInputApi3 {
    RmInputApi2 v2;
    /* プレイヤー (-1: 誰でも - つないでいる最初のパッド) のパッドの種類。0: つないでいない。 */
    int32_t (*padKind)(void* ctx, int32_t player);
    /* ボタンの名前を見せる種類 (ゲームの設定の ボタンの表示。自動: そのパッドの種類、ほか / なし: Xbox)。1..3。 */
    int32_t (*shownPadKind)(void* ctx, int32_t player);
    /* control の、プレイヤーに見せる名前 (UTF-8。パッド: "×"、"A" ...、キー: controlName と同じ)。getName と同じようにコピーする。 */
    uint32_t (*controlLabel)(void* ctx, int32_t control, int32_t player, char* buf, uint32_t cap);
    /* アクションのボタンの名前 (パッドをつないでいればパッドの最初の割り当て - UI のアクションは決定ボタンの
       入れ替えのとおり -、でなければ最初のキー)。 */
    uint32_t (*actionLabel)(void* ctx, const char* action, int32_t player, char* buf, uint32_t cap);
    /* プレイヤーにパッドの番号 (0..3) を付ける。それまでそのパッドを使っていた人とは入れ替え。0: 範囲の外。 */
    int (*setPlayerPad)(void* ctx, int32_t player, int32_t pad);
    /* プレイヤーのパッドの番号 (0..3)。-1: 範囲の外。 */
    int32_t (*playerPad)(void* ctx, int32_t player);
} RmInputApi3;

/* 入力、版 4: 版 3 のすべて (先頭に同じ並びで) と、キー設定の画面のためのもの。画面の 1 行 = アクションと向き
 * (direction: 0 以上 = +、負 = -。MoveX の「左へ」は -1)。列 device: 0 キー (キーボードとマウスのボタン)、1 パッド。
 * その行と列の割り当ては、その機器のもので向きが合う最初のもの (スティックの軸まるごとは列に出さない)。
 * 割り当ては遊ぶ人のもの (setBinding と同じ: saveBindings で残る)。 */
#define RM_PART_INPUT_VERSION4 4u
typedef struct RmInputApi4 {
    RmInputApi3 v3;
    /* 行と列の割り当ての control。0: 無い。 */
    int32_t (*rowControl)(void* ctx, const char* action, float direction, int32_t device);
    /* 行と列に入れる (前のものを置き換える。無ければ足す)。control / pressDirection は anyPressed が返したもの
       (スティックの軸は、その向きのもの PadLeftStickLeft ... にして入れる)。0: その列の機器のものでない / アクションが無い。 */
    int (*setRowControl)(void* ctx, const char* action, float direction, int32_t device, int32_t control, float pressDirection);
    /* そのボタン (control と pressDirection: 上と同じ) を使っている所 (UI のアクションは数えない) の数。
       index < 数 なら、その所のアクションの名前を buf に (getName と同じようにコピー) と *direction に向き (1 / -1)。 */
    uint32_t (*placesUsing)(void* ctx, int32_t control, float pressDirection, uint32_t index, char* buf, uint32_t cap, float* direction);
    /* 次のフレームの入力を、ゲーム (スクリプトのアクション・キー・マウスのボタン) とゲーム UI に渡さない (押されるのを
       待つ間、毎フレーム呼ぶ。呼ばなくなった次のフレームから元に戻る)。anyPressed だけはそのまま読める。 */
    void (*holdInput)(void* ctx);
} RmInputApi4;

/* ゲームの画面にあるマウス: "rm_engine.game_production.mouse"、1。画面はゲームの設定の 画面
 * (DIP、左上が (0, 0)、y は下向き) - エディターのゲームビューはそれに合わせて拡大・縮小される。 */
#define RM_PART_MOUSE "rm_engine.game_production.mouse"
#define RM_PART_MOUSE_VERSION 1u
typedef struct RmMouseApi {
    int (*position)(void* ctx, float out[2]); /* 0: ゲームの上にない (out: 最後にあった所) */
    void (*delta)(void* ctx, float out[2]);   /* 前のフレームから動いた (ゲームの上にないあいだは 0) */
    float (*wheel)(void* ctx);                /* このフレームのホイールの目盛り: + は手前から奥へ回したとき */
    void (*screenSize)(void* ctx, float out[2]);
} RmMouseApi;

/* マウス、版 2: 版 1 の 4 つ (先頭に同じ並びで) と、カーソルを隠す・閉じ込める (FPS や TPS の視点)。
 * setLocked(1): カーソルを隠し、ゲームの窓の真ん中に留める (書き出したゲームは ClipCursor で窓の中に
 * 閉じ込める)。そのあいだ delta はマウスが動いた量そのもの (端で止まらない)。
 * エンジンが放すことがある: ゲームの窓が前でなくなったとき、エディターの Play で Esc を押したとき
 * (Esc はゲームにも届く)。そのとき locked は 0 を返す - もう一度 setLocked(1) で閉じ込め直す。
 * setVisible(0): ゲームの上にあるあいだカーソルを描かない (閉じ込めない)。 */
#define RM_PART_MOUSE_VERSION2 2u
typedef struct RmMouseApi2 {
    RmMouseApi v1;
    void (*setVisible)(void* ctx, int visible);
    void (*setLocked)(void* ctx, int locked);
    int (*locked)(void* ctx);  /* いま閉じ込めている (エンジンが放したら 0) */
    int (*visible)(void* ctx); /* setVisible の値 */
} RmMouseApi2;

/* 時間: "rm_engine.game_production.time"、1。倍率はゲームのすべての dt (スクリプトの
 * Tick、システム、物理、パーティクル) に掛かる。0 でそれらが止まる (ポーズメニュー) - Tick は呼ばれ続ける。 */
#define RM_PART_TIME "rm_engine.game_production.time"
#define RM_PART_TIME_VERSION 1u
typedef struct RmTimeApi {
    float (*scale)(void* ctx);
    void (*setScale)(void* ctx, float scale);
    float (*unscaledDeltaTime)(void* ctx);
    double (*unscaledTime)(void* ctx);
    uint64_t (*frameCount)(void* ctx);
} RmTimeApi;

/* 時間、版 2 (2026-12-17。docs/NEXT_DESIGN.md 19-1): 版 1 の 5 つ (先頭に同じ並びで) と、物ごとの時間の速さと
 * ヒットストップ。物の速さはその物と子に掛かる (スクリプトの Tick の dt・アニメーション・パーティクル・Tween・
 * 回り続ける。物理は 0 = 止めるだけ)。全体の倍率 (setScale) とは別。
 * hitStop(e, seconds, tremor, cameraShake): e を seconds 秒止める (ゲームの時間で数える。止めている間なら長い方)。
 *   tremor: 止めている間の震えの強さ (位置の単位。0: 震えない)。cameraShake: 今のカメラを揺らす強さ (0: 揺らさない)。
 *   seconds <= 0: 止めるのをやめる。
 * hitStopLeft: 残りの秒数 (その物自身。0: 止めていない)。localScale: その物自身の速さ。
 * effectiveScale: 今その物が進む速さ (親の速さも掛け、止めていれば 0)。 */
#define RM_PART_TIME_VERSION2 2u
typedef struct RmTimeApi2 {
    RmTimeApi v1;
    void (*setLocalScale)(void* ctx, RmEntityId e, float scale);
    float (*localScale)(void* ctx, RmEntityId e);
    float (*effectiveScale)(void* ctx, RmEntityId e);
    void (*hitStop)(void* ctx, RmEntityId e, float seconds, float tremor, float cameraShake);
    float (*hitStopLeft)(void* ctx, RmEntityId e);
} RmTimeApi2;

/* コルーチン: "rm_engine.game_production.coroutines"、1。コルーチンのフレームは DLL のもの (C++20 の
 * コルーチン: RM.h の rm::Task)。エンジンは次にいつ動かすかを持つ。resume(frame, &next) は次の待ちまで
 * 動かして、その待ちを書く。コルーチンが終わったときは 0 を返す。destroy(frame) はそれを解放する (終わった
 * もの、または途中で止めたもの)。持ち主は、始めたときに動いていたフック (またはコルーチン) のスクリプト:
 * その EndPlay (またはエンティティが壊れる、シーンが切り替わる、ゲームが止まる、スクリプトが作り直される)
 * で止まる。 */
enum RmWaitKind {
    RmWait_Frames = 0,      /* `frames` フレーム (1: 次のフレーム) */
    RmWait_Seconds = 1,     /* ゲーム時間で `seconds` 秒 (時間の倍率が効く) */
    RmWait_RealSeconds = 2, /* 実時間で `seconds` 秒 */
    RmWait_Coroutine = 3    /* コルーチン `coroutine` が終わるまで */
};
typedef struct RmWait {
    uint32_t kind;
    uint32_t frames;
    double seconds;
    uint64_t coroutine;
} RmWait;
#define RM_PART_COROUTINES "rm_engine.game_production.coroutines"
#define RM_PART_COROUTINES_VERSION 1u
typedef struct RmCoroutinesApi {
    /* 最初の待ちまですぐ動かす: その id (0: すぐ終わった - destroy を呼んだ)。 */
    uint64_t (*start)(void* ctx, void* frame, int (*resume)(void* frame, RmWait* next), void (*destroy)(void* frame));
    void (*stop)(void* ctx, uint64_t id);
    void (*stopAll)(void* ctx); /* いま動いているスクリプトのすべてのコルーチン */
    int (*running)(void* ctx, uint64_t id);
} RmCoroutinesApi;

/* イベント: "rm_engine.game_production.events"、1。送るのはすぐで、届くのはこのフレームの Tick のあと
 * (スクリプトの OnEvent、その順に)。OnEvent の中で送ったものはその直後に来る。scope: 0 = すべての
 * エンティティ、1 = `target` だけ、2 = `target` とその下すべて。 */
#define RM_PART_EVENTS "rm_engine.game_production.events"
#define RM_PART_EVENTS_VERSION 1u
typedef struct RmEventsApi {
    void (*send)(void* ctx, uint32_t scope, RmEntityId target, const char* name, double number, const char* text, uint64_t textLen,
                 RmEntityId entity);
} RmEventsApi;

/* エンティティ、その他: "rm_engine.game_production.entity"、1。タグとレイヤーは名前 (ゲームの設定が
 * 並べる)。"" = なし (レイヤーの "": 既定のもの、番号 0)。 */
#define RM_PART_ENTITY "rm_engine.game_production.entity"
#define RM_PART_ENTITY_VERSION 1u
typedef struct RmEntityApi {
    uint32_t (*getTag)(void* ctx, RmEntityId e, char* buf, uint32_t cap);
    void (*setTag)(void* ctx, RmEntityId e, const char* utf8);
    uint32_t (*getLayer)(void* ctx, RmEntityId e, char* buf, uint32_t cap);
    void (*setLayer)(void* ctx, RmEntityId e, const char* utf8);
    /* レイヤーの番号: "" は 0、ゲームの設定の レイヤー は並んでいる順に 1、2 ...。-1: ない。 */
    int32_t (*layerIndex)(void* ctx, const char* name);
    /* このタグのエンティティ (階層の順): いくつあるか、最初の `cap` 個をコピーする。 */
    uint32_t (*findWithTag)(void* ctx, const char* tag, RmEntityId* out, uint32_t cap);
    /* `e` の子 (0: いちばん上の階層) を順に: いくつあるか、最初の `cap` 個をコピーする。 */
    uint32_t (*children)(void* ctx, RmEntityId e, RmEntityId* out, uint32_t cap);
    /* `e` を (その下のものといっしょに) `parent` の下の、子の中の `index` の位置へ動かす
       (-1: 最後)。keepWorld: ワールドでは今の位置のまま (Transform が変わる)。0: 断った
       (自分の中へ、そんなエンティティはない)。 */
    int (*setParent)(void* ctx, RmEntityId e, RmEntityId parent, int keepWorld, int32_t index);
    void (*setName)(void* ctx, RmEntityId e, const char* utf8);
} RmEntityApi;

/* グローバル変数 (ゲームの設定の グローバル変数) を名前で: "rm_engine.game_production.globals"、1。
 * `type` はスクリプトがそれをどう持つか: RmField_Bool (int32_t の 0 / 1)、RmField_Int (int32_t)、
 * RmField_Float (float)、RmField_Vec2 (float[2])、RmField_Vec3 (float[3])。エンジンは変数自身の型との
 * 間で変換する (文字の変数は、文字としてだけ読み書きできる)。0 = そんな変数はない (1 度だけ知らせる。
 * `out` はそのまま)。 */
#define RM_PART_GLOBALS "rm_engine.game_production.globals"
#define RM_PART_GLOBALS_VERSION 1u
typedef struct RmGlobalsApi {
    int (*get)(void* ctx, const char* name, uint32_t type, void* out);
    int (*set)(void* ctx, const char* name, uint32_t type, const void* value);
    /* 文字として (数の変数: その文字、"3" / "1.5" / "true" / "1, 2"): getName と同じようにコピーし、
       全体の長さを返す。 */
    uint64_t (*getString)(void* ctx, const char* name, char* buf, uint64_t cap);
    int (*setString)(void* ctx, const char* name, const char* utf8, uint64_t len);
} RmGlobalsApi;

/* すべてのグローバル変数をスロットに保存する ("0"、"auto": 英字、数字、_ と -): "rm_engine.
 * game_production.save"、1。1 = できた、0 = できなかった (コンソールに知らせる)。 */
#define RM_PART_SAVE "rm_engine.game_production.save"
#define RM_PART_SAVE_VERSION 1u
typedef struct RmSaveApi {
    int (*write)(void* ctx, const char* slot);
    int (*read)(void* ctx, const char* slot);
    int (*exists)(void* ctx, const char* slot);
    int (*remove)(void* ctx, const char* slot);
} RmSaveApi;

/* セーブ、版 2: 版 1 の 4 つと、世界 (部品「セーブする」を付けた物の位置・有効・部品の値) のセーブ。
 * writeWorld: グローバル変数と今のシーンの世界をスロットに書く。readWorld: グローバル変数をすぐ読み、
 * 世界はこのフレームの後で (セーブしたシーンを読み直し、その上に当てる。シーンの切り替えと同じ: スクリプト
 * は EndPlay と BeginPlay を受ける)。hasWorld: そのスロットに世界がある。1 = できた、0 = できなかった。 */
#define RM_PART_SAVE_VERSION2 2u
typedef struct RmSaveApi2 {
    int (*write)(void* ctx, const char* slot);
    int (*read)(void* ctx, const char* slot);
    int (*exists)(void* ctx, const char* slot);
    int (*remove)(void* ctx, const char* slot);
    int (*writeWorld)(void* ctx, const char* slot);
    int (*readWorld)(void* ctx, const char* slot);
    int (*hasWorld)(void* ctx, const char* slot);
} RmSaveApi2;

/* ゲームそのもの: "rm_engine.game_production.game"、1。quit: このフレームのあとでゲームが終わる
 * (書き出したゲームのウィンドウが閉じる。エディターの Play は ■ のように止まる)。 */
#define RM_PART_GAME "rm_engine.game_production.game"
#define RM_PART_GAME_VERSION 1u
typedef struct RmGameApi {
    void (*quit)(void* ctx);
} RmGameApi;

/* シーンの切り替えの演出 (docs/SCENE_TRANSITION.md)。kind は RM_TRANSITION_*。数はエンジンが欄の範囲に収める
 * (秒 0..30、色 0..1、ぼかし 0..1 ...)。`size` は sizeof(RmTransition) (後で欄を足しても古いスクリプトが読める)。 */
#define RM_TRANSITION_CUT 0
#define RM_TRANSITION_FADE 1
#define RM_TRANSITION_CROSSFADE 2
#define RM_TRANSITION_WIPE 3
#define RM_TRANSITION_IRIS 4
#define RM_TRANSITION_SLIDE 5
#define RM_TRANSITION_MOSAIC 6
#define RM_TRANSITION_CRACK 7
#define RM_TRANSITION_RULE_IMAGE 8
typedef struct RmTransition {
    uint32_t size;
    int32_t kind;
    float seconds;
    float color[4];   /* 幕の色 (r g b a) */
    int32_t ease;     /* 0 一定 1 In 2 Out 3 InOut 4 Bounce 5 Back */
    int32_t reveal;   /* ワイプ・アイリス: 0 = 単色の幕、1 = 次のシーンがのぞく */
    float angle;      /* ワイプ: 度 (0 = 左から右、90 = 上から下) */
    int32_t shape;    /* アイリス: 0 丸 1 星 */
    int32_t direction; /* スライド: 0 左へ 1 右へ 2 上へ 3 下へ */
    float cell;       /* モザイク: 一番粗いときのマス目 (DIP) */
    float shardSize;  /* 画面割れ: 破片の大きさ (画面の短い辺に対する割合) */
    char image[RM_ASSET_ID_SIZE]; /* 絵で切る: 画像のアセットの id ("" = なし) */
    float softness;   /* 絵で切る: 境目のぼかし 0..1 */
} RmTransition;

/* ゲームそのもの、版 2: 版 1 の quit と、演出つきのシーンの切り替え。how が null ならゲームの設定の既定の演出
 * (loadScene と同じ)。1 = 頼んだ、0 = そんなシーンはない / 切り替えの途中なので捨てた (どちらもコンソールに知らせる)。
 * transitioning: 1 = 切り替えを頼んだ後で、演出が終わるまで (その間 UI のボタンは押せず、ほかの切り替えは捨てる)。 */
#define RM_PART_GAME_VERSION2 2u
typedef struct RmGameApi2 {
    void (*quit)(void* ctx);
    int (*loadScene)(void* ctx, const char* nameUtf8, const RmTransition* how);
    int (*loadSceneAt)(void* ctx, int32_t index, const RmTransition* how);
    int (*transitioning)(void* ctx);
} RmGameApi2;

/* ゲームそのもの、版 3 (docs/SCENE_LOADING.md): 版 2 の全部と、シーンを裏で読む・重ねて読む・切り替えても残す。
 * 名前はゲームのシーンの一覧の名前 (loadScene と同じ)。
 * preload: 裏で読み始める (切り替えない。後の loadScene はすぐ切り替わる)。1 = 頼んだ、0 = そんなシーンはない。
 * loadProgress: 読んでいるシーンの進み具合 0..1 (読んでいない: 1)。戻らない。
 * loading / loadingScene: 読んでいる途中か (1) / そのシーンの名前 (sceneName と同じようにコピーし、全体の長さを返す)。
 * addScene: 今のシーンに重ねて読む (読み終わったフレームの後で足す)。1 = 頼んだ、0 = 今のシーン・足してある・切り替えの途中 …
 * removeScene: 重ねて読んだシーンの物を消す (フレームの終わりに EndPlay)。sceneAdded: 足し終わっているか。
 * keep: エンティティに「シーンを切り替えても残す」を付ける / 外す (keep 0)。保存はしない。isKept: それか親に付いているか。 */
#define RM_PART_GAME_VERSION3 3u
typedef struct RmGameApi3 {
    void (*quit)(void* ctx);
    int (*loadScene)(void* ctx, const char* nameUtf8, const RmTransition* how);
    int (*loadSceneAt)(void* ctx, int32_t index, const RmTransition* how);
    int (*transitioning)(void* ctx);
    int (*preload)(void* ctx, const char* nameUtf8);
    float (*loadProgress)(void* ctx);
    int (*loading)(void* ctx);
    uint32_t (*loadingScene)(void* ctx, char* buf, uint32_t cap);
    int (*addScene)(void* ctx, const char* nameUtf8);
    int (*removeScene)(void* ctx, const char* nameUtf8);
    int (*sceneAdded)(void* ctx, const char* nameUtf8);
    int (*keep)(void* ctx, RmEntityId e, int keep);
    int (*isKept)(void* ctx, RmEntityId e);
} RmGameApi3;

/* 物の見た目: "rm_engine.game_production.object"、1。color: 物の「色」(掛ける色と透明度。r g b a、0..1) - 3D は
 * メッシュ、2D はスプライトの欄 (どれが答えるかは空間のプラグイン。どちらも無い物は 0 を返し、out はそのまま)。
 * setColor: 0..1 に収めて書く (Play のシーンの値。保存はしない)。0 = 色を持つ部品が無い。 */
#define RM_PART_OBJECT "rm_engine.game_production.object"
#define RM_PART_OBJECT_VERSION 1u
typedef struct RmObjectApi {
    int (*color)(void* ctx, RmEntityId e, float out[4]);
    int (*setColor)(void* ctx, RmEntityId e, const float color[4]);
} RmObjectApi;

/* デバッグの文字: "rm_engine.game_production.debug_text"、1。線 (rm::Debug::Line) と同じく、動いている間は
 * エディターのゲームビュー (と、世界の場所のものはシーンビュー) に出し、書き出したゲームではデバッグコンソールの
 * `lines script on` の間だけ出す (そうでなければ何もしない)。where: RM_DEBUG_TEXT_*。at: 画面 = ゲームの画面の
 * DIP (左上が 0、y は下向き。文字の左上)、3D = 世界の場所 (画面へ映した所が文字の真ん中の下)、2D = 平面の場所
 * (同じ)。size: 文字の大きさ (DIP。0 以下: 14)。seconds <= 0: このフレームだけ。 */
#define RM_PART_DEBUG_TEXT "rm_engine.game_production.debug_text"
#define RM_PART_DEBUG_TEXT_VERSION 1u
#define RM_DEBUG_TEXT_SCREEN 0
#define RM_DEBUG_TEXT_3D 1
#define RM_DEBUG_TEXT_2D 2
typedef struct RmDebugTextApi {
    void (*text)(void* ctx, int32_t where, const float at[3], const char* utf8, const float color[4], float size, float seconds);
} RmDebugTextApi;

/* 乱数: "rm_engine.game_production.random"、1 (2026-12-11)。rm::Random の流れはエンジンが 1 本持つ (どのスクリプトも同じ
 * 流れ)。種は Play / ゲームの始めにエンジンが決め、リプレイ (エディターの「記録して Play」) はその種を記録して同じ数を出す。
 * next: 次の 64 ビット。seed: rm::Random::Seed (同じ種なら同じ数の並び)。 */
#define RM_PART_RANDOM "rm_engine.game_production.random"
#define RM_PART_RANDOM_VERSION 1u
typedef struct RmRandomApi {
    uint64_t (*next)(void* ctx);
    void (*seed)(void* ctx, uint64_t seed);
} RmRandomApi;

/* リプレイ: "rm_engine.game_production.replay"、1 (2026-12-11)。state: 0 = 普通、1 = 記録している、2 = 再生している
 * (エディターの「記録して Play」/「リプレイを再生」。書き出したゲームはいつも 0)。再生の間はセーブを書かない、などに使う。 */
#define RM_PART_REPLAY "rm_engine.game_production.replay"
#define RM_PART_REPLAY_VERSION 1u
typedef struct RmReplayApi {
    int (*state)(void* ctx);
} RmReplayApi;

/* ゴースト: "rm_engine.game_production.ghost"、1 (2026-12-11)。物の世界での位置・回転・大きさを 1 秒に 30 回記録し、
 * 別の物をその道で動かす (タイムアタックの前の走り)。名前は英字・数字・_・- だけ (セーブと同じフォルダの ghost_<名前>.json)。
 * record: e の記録を最初から始める。save: e の今までの記録を `name` に書く (記録は続く)。play: `name` の記録で e を最初から動かす。
 * stop: e の記録と再生をやめる。playing / recording: 1 = している。exists / remove: ファイルがあるか / 消す。length: 記録の秒数 (無い: 0)。
 * どれも 0 = できなかった (理由はコンソールに)。 */
#define RM_PART_GHOST "rm_engine.game_production.ghost"
#define RM_PART_GHOST_VERSION 1u
typedef struct RmGhostApi {
    int (*record)(void* ctx, RmEntityId e);
    int (*save)(void* ctx, RmEntityId e, const char* name);
    int (*play)(void* ctx, RmEntityId e, const char* name);
    void (*stop)(void* ctx, RmEntityId e);
    int (*playing)(void* ctx, RmEntityId e);
    int (*recording)(void* ctx, RmEntityId e);
    int (*exists)(void* ctx, const char* name);
    int (*remove)(void* ctx, const char* name);
    float (*length)(void* ctx, const char* name);
} RmGhostApi;

/* チェックポイント: "rm_engine.game_production.checkpoint"、1 (2026-12-18。Checkpoint.h)。部品「チェックポイント」を通った物の戻る場所。
 * respawn: e を最後に通ったチェックポイントへ戻す (位置と、欄で選べば向き。別のシーンや「通った時に戻す」はシーンを読み直してから)。
 *   0 = できなかった (まだ通っていない・e が無い・シーンの切り替えの途中)。reached: 1 = 戻る場所がある。
 * current: 今のシーンの戻る場所のチェックポイント (無い・別のシーン: 0)。clear: 戻る場所を忘れる (最初から遊び直す)。 */
#define RM_PART_CHECKPOINT "rm_engine.game_production.checkpoint"
#define RM_PART_CHECKPOINT_VERSION 1u
typedef struct RmCheckpointApi {
    int (*respawn)(void* ctx, RmEntityId e);
    int (*reached)(void* ctx);
    RmEntityId (*current)(void* ctx);
    void (*clear)(void* ctx);
} RmCheckpointApi;

/* フォトモード: "rm_engine.game_production.photo"、1 (2026-12-18。PhotoMode.h)。時間を止め、自由なカメラで撮る。
 * enter / exit: 入る・出る (enter: 0 = ゲームの設定の「フォトモード」の「使う」がオフ・カメラが無い)。active: 1 = 入っている。
 * take: 次に描いた絵 (ゲーム UI を除く) を PNG に (フォトモードでなくても撮れる)。0 = 置き場が無い。
 * setUiHidden / uiHidden: ゲームの画面の上の物 (ゲーム UI …) を描かない。setValue / value: 見た目の値 (RM_PHOTO_*。入っている間だけ
 * 効き、出ると元に戻る)。reset: 値を全部最初に。 */
#define RM_PART_PHOTO "rm_engine.game_production.photo"
#define RM_PART_PHOTO_VERSION 1u
#define RM_PHOTO_ZOOM 0         /* 寄る (1 = そのまま。0.25〜8) */
#define RM_PHOTO_EXPOSURE 1     /* 露出に足す (EV。3D) */
#define RM_PHOTO_FOCUS 2        /* ピントの距離 (m。0 = 被写界深度はそのまま。3D) */
#define RM_PHOTO_BLUR 3         /* ぼけの強さ (0〜6。ピントの距離が 0 より大きいとき。3D) */
#define RM_PHOTO_CONTRAST 4     /* コントラスト (1 = そのまま。3D) */
#define RM_PHOTO_SATURATION 5   /* 彩度 (1 = そのまま。3D) */
#define RM_PHOTO_TEMPERATURE 6  /* 色温度に足す (-100〜100。3D) */
#define RM_PHOTO_VIGNETTE 7     /* ビネットの強さ (0 = そのまま。0〜1。3D) */
#define RM_PHOTO_FILTER 8       /* フィルター (0 なし・1 白黒・2 セピア。3D) */
#define RM_PHOTO_VALUES 9
typedef struct RmPhotoApi {
    int (*active)(void* ctx);
    int (*enter)(void* ctx);
    void (*exit)(void* ctx);
    int (*take)(void* ctx);
    void (*setUiHidden)(void* ctx, int hidden);
    int (*uiHidden)(void* ctx);
    void (*setValue)(void* ctx, int which, float value);
    float (*value)(void* ctx, int which);
    void (*reset)(void* ctx);
} RmPhotoApi;

/* データのアセット: "rm_engine.game_production.data"、1 (2026-12-18。DataAssets.h)。スクリプトの RM_STRUCT の値を .rmdata に置いたもの。
 * typeName: その型の C++ の名前 (RmStructDesc::name と同じ)。返す値は Play の間生きている読むだけのもの (DLL のメモリ。初めて
 * 読むときに作る)。get: guid の物 (null: 無い・型が違う)。count / at: その型の全部 (ファイルの名前の順)。find: ファイルの名前
 * (.rmdata を除く) で。name: 値のファイルの名前をコピーし (0 で終わる)、全体の長さを返す (知らない値: 0)。 */
#define RM_PART_DATA "rm_engine.game_production.data"
#define RM_PART_DATA_VERSION 1u
typedef struct RmDataApi {
    const void* (*get)(void* ctx, const char* guid, const char* typeName);
    uint32_t (*count)(void* ctx, const char* typeName);
    const void* (*at)(void* ctx, const char* typeName, uint32_t index);
    const void* (*find)(void* ctx, const char* typeName, const char* nameUtf8);
    uint32_t (*name)(void* ctx, const void* value, char* buf, uint32_t cap);
} RmDataApi;

/* スクリプトの DLL が書き出す、たった 1 つの関数 (rmgen が書く)。`abi` が DLL を作った版と
   違うときは null を返す。 */
typedef const RmModule* (*RmModuleInitFn)(const RmApi* api, uint32_t abi);
/* DLL の "RmDataTypes" (2026-12-18): データのアセットになれる型 (スクリプトの RM_STRUCT 全部) と、その数。前の DLL には無い。 */
typedef const RmStructDesc* const* (*RmDataTypesFn)(uint32_t* count);

#ifdef __cplusplus
}
#endif

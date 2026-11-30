// アセット ID (core/asset) のテスト: 種類、.meta の文字列、Reconcile (ファイルが増えた・消えた・
// 動いた・名前が変わったあと、どのファイルがどの ID を持つか)、フォルダ木の並び、実際のフォルダ
// (一時フォルダ: 走査、.meta の書き込み、.meta なしでファイルを動かす、ID を読み戻す)。

#include "Test.h"

#include "base/Utf.h"
#include "core/asset/AssetFiles.h"
#include "core/asset/AssetIndex.h"
#include "core/asset/ImportSettings.h"
#include "editor/app/Worker.h"
#include "editor/assets/AssetGrid.h"
#include "rm_engine/space3d/runtime/Mesh.h"
#include "rm_engine/space3d/runtime/MeshFile.h"
#include "core/reflect/Reflect.h"

#include <windows.h>

#include <chrono>
#include <format>
#include <filesystem>
#include <stop_token>
#include <thread>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::asset;

namespace {

// ID は "00..01", "00..02" ... の順: 新しい ID が何になるか前もって分かる。
struct Counter {
    uint64_t next = 1;
    std::string operator()() { return GuidFromNumbers(0, next++); }
};

const Entry* At(const Plan& p, std::string_view path) {
    for (const Entry& e : p.entries) {
        if (e.path == path) return &e;
    }
    return nullptr;
}

std::string G(uint64_t n) { return GuidFromNumbers(0xabc, n); }

}  // namespace

RM_TEST(Asset_Kinds) {
    CHECK(KindOf("Tree.FBX", false) == Kind::Model);
    CHECK(KindOf("a/b/sky.png", false) == Kind::Image);
    CHECK(KindOf("song.ogg", false) == Kind::Audio);
    CHECK(KindOf("notes", false) == Kind::Other);
    CHECK(KindOf("Models", true) == Kind::Folder);
    CHECK(KindKey(Kind::Model) == "model" && KindFromKey("image") == Kind::Image && !KindFromKey("mesh"));
    CHECK(KindMatches(Kind::Model, "model"));
    CHECK(KindMatches(Kind::Image, "model, image"));
    CHECK(!KindMatches(Kind::Audio, "model,image"));
    CHECK(KindMatches(Kind::Other, ""));    // 空 = どのファイルでも ...
    CHECK(!KindMatches(Kind::Folder, ""));  // ... ただしフォルダは除く
    CHECK(ValidKindFilter("") && ValidKindFilter("image,model") && !ValidKindFilter("image,mesh"));
}

RM_TEST(Asset_Paths) {
    CHECK(ParentOf("a/b/c.png") == "a/b" && ParentOf("c.png").empty());
    CHECK(FileNameOf("a/b/c.png") == "c.png" && FileNameOf("c.png") == "c.png");
    CHECK(Extension("a/B.PNG") == ".png" && Extension("Makefile").empty() && Extension(".gitignore").empty());
    CHECK(Join("", "x") == "x" && Join("a/b", "x") == "a/b/x");
    CHECK(Ignored(".git") && Ignored("desktop.ini") && Ignored("Thumbs.db") && Ignored("a.png.meta") && !Ignored("a.png"));
    CHECK(IsGuid(GuidFromNumbers(1, 2)) && !IsGuid("ABCDEF0123456789abcdef0123456789") && !IsGuid("12"));
}

RM_TEST(Asset_MetaKeepsOtherKeys) {
    const std::string g = G(1);
    const std::string text = MetaText("", g);
    CHECK(GuidInMeta(text) == g);
    // 新しい版 (またはプラグイン) がキーを増やして書いた: ID を書き直しても残る。
    const std::string withMore = R"({"guid": "0000000000000abc0000000000000001", "import": {"scale": 2}})";
    const std::string again = MetaText(withMore, G(2));
    CHECK(GuidInMeta(again) == G(2));
    CHECK(again.find("\"scale\"") != std::string::npos);
    CHECK(!GuidInMeta("not json") && !GuidInMeta(R"({"guid": "short"})") && !GuidInMeta("[]"));
}

RM_TEST(Asset_Reconcile_NewAndKept) {
    Counter ids;
    // 最初の走査: まだどれにも ID がない。
    std::vector<Found> found = {{"Models", true, ""}, {"Models/Tree.fbx", false, ""}, {"sky.png", false, ""}};
    Plan p = Reconcile({}, found, {}, ids);
    CHECK(p.entries.size() == 3 && p.writes.size() == 3 && p.moves.empty());
    CHECK(At(p, "Models/Tree.fbx")->guid == GuidFromNumbers(0, 2));
    // 次の走査: すべてに .meta がある - 書くものはない。
    for (Found& f : found) f.metaGuid = At(p, f.path)->guid;
    Plan q = Reconcile(p.entries, found, {}, ids);
    CHECK(q.writes.empty() && q.moves.empty() && q.entries == p.entries);
}

RM_TEST(Asset_Reconcile_MovedWithoutMeta) {
    // エクスプローラーが Tree.fbx を Props/ に動かしたが、.meta は残った (孤児)。
    Counter ids;
    const std::vector<Entry> before = {{"Models", G(1), true}, {"Models/Tree.fbx", G(2), false}, {"Props", G(3), true}};
    const std::vector<Found> found = {{"Models", true, G(1)}, {"Props", true, G(3)}, {"Props/Tree.fbx", false, ""}};
    const std::vector<Orphan> orphans = {{"Models/Tree.fbx", G(2)}};
    const Plan p = Reconcile(before, found, orphans, ids);
    CHECK(At(p, "Props/Tree.fbx")->guid == G(2));  // 同じ ID: 参照は今も見つけられる
    CHECK(p.moves.size() == 1 && p.moves[0].from == "Models/Tree.fbx" && p.moves[0].to == "Props/Tree.fbx");
    CHECK(p.writes.size() == 1 && p.writes[0].guid == G(2) && p.writes[0].name == "Tree.fbx");  // 動いた .meta が自分の名前を持つ
    CHECK(!p.notes.empty());
}

RM_TEST(Asset_Reconcile_RenamedWithoutMeta) {
    Counter ids;
    // 同じフォルダ内で名前を変えた (rock.png -> stone.png): そこで消えたのは 1 つだけ、新しいのも 1 つだけ。
    const std::vector<Found> found = {{"Tex", true, G(1)}, {"Tex/stone.png", false, ""}, {"Tex/grass.png", false, G(3)}};
    const std::vector<Orphan> orphans = {{"Tex/rock.png", G(2)}};
    const Plan p = Reconcile({}, found, orphans, ids);
    CHECK(At(p, "Tex/stone.png")->guid == G(2));
    CHECK(p.moves.size() == 1 && p.moves[0].to == "Tex/stone.png");
    // その拡張子の新しいファイルが 2 つ: どちらか分からない - 両方に新しい ID を付け、孤児は残る。
    const std::vector<Found> two = {{"Tex", true, G(1)}, {"Tex/a.png", false, ""}, {"Tex/b.png", false, ""}};
    const Plan q = Reconcile({}, two, orphans, ids);
    CHECK(At(q, "Tex/a.png")->guid != G(2) && At(q, "Tex/b.png")->guid != G(2));
    CHECK(q.moves.empty() && q.writes.size() == 2);
    // 別の拡張子は別のもの。
    const std::vector<Found> other = {{"Tex", true, G(1)}, {"Tex/stone.jpg", false, ""}};
    CHECK(At(Reconcile({}, other, orphans, ids), "Tex/stone.jpg")->guid != G(2));
}

RM_TEST(Asset_Reconcile_FolderRenamed) {
    // エクスプローラーでフォルダの名前を変えた: 中のものは .meta ごと動いた。フォルダ自身の .meta
    // ("Old.meta"、フォルダの隣) は残った - 名前変更の規則でフォルダは ID を保つ。
    Counter ids;
    const std::vector<Found> found = {{"New", true, ""}, {"New/a.png", false, G(2)}};
    const std::vector<Orphan> orphans = {{"Old", G(1)}};
    const std::vector<Entry> before = {{"Old", G(1), true}, {"Old/a.png", G(2), false}};
    const Plan p = Reconcile(before, found, orphans, ids);
    CHECK(At(p, "New")->guid == G(1));
    CHECK(At(p, "New/a.png")->guid == G(2));
}

RM_TEST(Asset_Reconcile_MetaDeletedOrCopied) {
    Counter ids;
    // .meta が消されたが、ファイルは元の場所にある: 前回の走査の ID が戻る。
    const std::vector<Entry> before = {{"a.png", G(1), false}};
    const Plan p = Reconcile(before, std::vector<Found>{{"a.png", false, ""}}, {}, ids);
    CHECK(At(p, "a.png")->guid == G(1) && p.writes.size() == 1 && p.writes[0].guid == G(1));
    // .meta ごと作ったコピー: ID の元のパスにあるほうが ID を保ち、コピーは新しい ID をもらう。
    const std::vector<Found> copied = {{"a - copy.png", false, G(1)}, {"a.png", false, G(1)}};
    const Plan q = Reconcile(before, copied, {}, ids);
    CHECK(At(q, "a.png")->guid == G(1));
    CHECK(At(q, "a - copy.png")->guid != G(1) && IsGuid(At(q, "a - copy.png")->guid));
    CHECK(q.writes.size() == 1 && q.writes[0].path == "a - copy.png");
    // ID をまだ持っているファイルがある孤児 (.meta の迷子のコピー) は、もう使わない。
    const Plan r = Reconcile({}, std::vector<Found>{{"a.png", false, G(1)}, {"b.png", false, ""}},
                             std::vector<Orphan>{{"b2.png", G(1)}}, ids);
    CHECK(At(r, "b.png")->guid != G(1));
}

RM_TEST(Asset_DisplayOrder) {
    const std::vector<Entry> e = {{"z.txt", G(1), false}, {"B", G(2), true}, {"a", G(3), true}, {"a/x.png", G(4), false},
                                  {"B/c", G(5), true},   {"Y.png", G(6), false}};
    const std::vector<size_t> order = DisplayOrder(e);
    std::vector<std::string> paths;
    for (const size_t i : order) paths.push_back(e[i].path);
    // フォルダが先 (名前は大文字小文字を無視)、それぞれの直後に中身。そのあとファイル
    const std::vector<std::string> want = {"a", "a/x.png", "B", "B/c", "Y.png", "z.txt"};
    CHECK(paths == want);
    CHECK(NumberOf(G(1)) == NumberOf(G(1)) && NumberOf(G(1)) != NumberOf(G(2)) && NumberOf("") != 0);
}

RM_TEST(Asset_Index) {
    Index idx;
    idx.Set({{"a.png", G(1), false}, {"M", G(2), true}});
    CHECK(idx.ByGuid(G(2)) && idx.ByGuid(G(2))->path == "M");
    CHECK(idx.ByPath("a.png") && idx.ByPath("a.png")->guid == G(1));
    CHECK(!idx.ByGuid(G(3)) && !idx.ByPath("b.png"));
}

RM_TEST(Asset_FilesOnDisk) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / L"rm_asset_test" / L"Assets";
    fs::remove_all(root.parent_path(), ec);
    fs::create_directories(root / L"モデル", ec);
    auto write = [](const fs::path& p, const char* text) { std::ofstream(p, std::ios::binary) << text; };
    write(root / L"モデル" / L"木.fbx", "x");
    write(root / L"sky.png", "y");
    write(root / L"desktop.ini", "ignored");

    std::vector<std::string> notes;
    const std::vector<Entry> first = Update(root, {}, notes);
    CHECK(first.size() == 3);  // フォルダ、モデル、画像 (desktop.ini は除く)
    CHECK(fs::exists(root / L"モデル.meta") && fs::exists(root / L"sky.png.meta"));
    std::string treeGuid;
    for (const Entry& e : first) {
        if (e.path == "モデル/木.fbx") treeGuid = e.guid;
    }
    CHECK(IsGuid(treeGuid));
    // ゲームが読むもの (何も書かない): 同じ ID。
    const std::vector<Entry> read = ReadIndex(root);
    CHECK(read.size() == 3);

    // エディターの外で .meta なしで動かした: ID はついていき、.meta も同じ。
    fs::rename(root / L"モデル" / L"木.fbx", root / L"木.fbx", ec);
    const std::vector<Entry> second = Update(root, first, notes);
    std::string movedGuid;
    for (const Entry& e : second) {
        if (e.path == "木.fbx") movedGuid = e.guid;
    }
    CHECK(movedGuid == treeGuid);
    CHECK(fs::exists(root / L"木.fbx.meta") && !fs::exists(root / L"モデル" / L"木.fbx.meta"));
    // もう一度走査しても何も変わらない。
    CHECK(Update(root, second, notes) == second);
    fs::remove_all(root.parent_path(), ec);
}

RM_TEST(Asset_KindsOfReflectedFields) {
    // 反射型すべての AssetKind="..." は、実在する種類の名前になっている (rmgen は形だけ調べる)。
    for (const reflect::TypeDesc* t : reflect::AllTypes()) {
        for (const reflect::FieldDesc& f : t->fields) {
            if (f.assetKinds && !ValidKindFilter(f.assetKinds)) CHECK(!"unknown AssetKind");
        }
    }
}

RM_TEST(Asset_ImportSettingsInMeta) {
    // .meta の "import" オブジェクトと、別のものを持つ新しい文字列: ID とほかのキーは残る。
    const std::string meta = R"({"guid": "0000000000000abc0000000000000001", "memo": 1, "import": {"scale": 0.5, "future": true}})";
    const json::Value imp = ImportInMeta(meta);
    CHECK(imp.Get("scale").AsDouble() == 0.5);
    CHECK(ImportInMeta("{}").IsObject() && ImportInMeta("broken").IsObject());
    json::Value changed = imp;
    changed.Set("scale", 2.0);
    const std::string text = MetaWithImport(meta, changed);
    CHECK(GuidInMeta(text) == G(1));
    CHECK(text.find("\"memo\"") != std::string::npos && text.find("\"future\"") != std::string::npos);
    CHECK(ImportInMeta(text).Get("scale").AsDouble() == 2.0);
    // ID を書き直しても設定は残る (MetaText はほかのキーをすべて残す)。
    CHECK(ImportInMeta(MetaText(text, G(2))).Get("scale").AsDouble() == 2.0);
    // 型付き: ローダーが読む形 (足りないものは既定値、範囲は保つ)。
    ModelImport m;
    reflect::Load(m, *json::Parse(R"({"scale": 0, "axes": "ZUpRight"})"));
    CHECK(m.scale == 0.0001f && m.axes == ModelAxes::ZUpRight && m.unit == ModelUnit::Auto && !m.turnAround);
    CHECK(ImportTypeOf(Kind::Model) == &reflect::TypeOf<ModelImport>() && ImportTypeOf(Kind::Image) == &reflect::TypeOf<ImageImport>());
    CHECK(ImportTypeOf(Kind::Audio) == &reflect::TypeOf<SoundImport>());
    CHECK(ImportTypeOf(Kind::Text) == nullptr && ImportTypeOf(Kind::Folder) == nullptr);
}

RM_TEST(Asset_ImportSettings_OldSharpIsTheFilter) {
    // 2026-11-18 より前、画像のフィルターは "sharp": true / false だった。"filter" として読む。すでに
    // あればそちらが勝つ。古いキーは消える (それ抜きで書き戻す)。
    const json::Value dots = ImportInMeta(R"({"guid": "0000000000000abc0000000000000001", "import": {"sharp": true, "maxSize": 512}})");
    CHECK(dots.Get("filter").AsString() == "Sharp" && dots.Get("sharp").IsNull() && dots.Get("maxSize").AsInt() == 512);
    CHECK(ImportInMeta(R"({"import": {"sharp": false}})").Get("filter").AsString() == "Smooth");
    CHECK(ImportInMeta(R"({"import": {"sharp": false, "filter": "Sharp"}})").Get("filter").AsString() == "Sharp");
    // 2026-11-20 より前、モデルは "up": "Y" / "Z" だった。Z は「Z が上・右手系」、Y は自動 (同じ読み方)。
    const json::Value zUp = ImportInMeta(R"({"import": {"up": "Z", "scale": 0.5}})");
    CHECK(zUp.Get("axes").AsString() == "ZUpRight" && zUp.Get("up").IsNull() && zUp.Get("scale").AsDouble() == 0.5);
    const json::Value yUp = ImportInMeta(R"({"import": {"up": "Y"}})");
    CHECK(yUp.Get("axes").IsNull() && yUp.Get("up").IsNull());
    ImageImport img;
    reflect::Load(img, dots);
    CHECK(img.filter == TextureFilter::Sharp && img.wrap == TextureWrap::Repeat && img.mipmaps && !img.keepCoverage && !img.streaming);
    // 既定値: なめらか、くり返し、ミップマップあり。
    const ImageImport plain;
    CHECK(plain.filter == TextureFilter::Smooth && plain.mipmaps && plain.coverageCutoff == 0.5f);
}

RM_TEST(Asset_ImportSettingsOnDisk) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / L"rm_asset_import_test";
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const fs::path file = root / L"木.obj";
    std::ofstream(file, std::ios::binary) << "v 0 0 0\n";
    std::vector<std::string> notes;
    Update(root, {}, notes);  // ID
    const auto before = ChangedAt(file, ec);
    CHECK(!ec);
    CHECK(ReadImport<ModelImport>(file).scale == 1.f);  // まだない: 既定値
    json::Value imp = json::Value::MakeObject();
    imp.Set("scale", 0.01);
    imp.Set("up", "Z");
    CHECK(WriteImportJson(file, imp));
    const ModelImport m = ReadImport<ModelImport>(file);
    CHECK(m.scale == 0.01f && m.axes == ModelAxes::ZUpRight);  // (古い "up": "Z" も読める)
    CHECK(ChangedAt(file, ec) >= before);
    // ID は今もあり、フォルダをもう一度走査しても設定は残る。
    const std::vector<Entry> again = Update(root, {}, notes);
    CHECK(again.size() == 1 && IsGuid(again[0].guid));
    CHECK(ReadImport<ModelImport>(file).axes == ModelAxes::ZUpRight);
    ChangedAt(root / L"無い.obj", ec);
    CHECK(static_cast<bool>(ec));
    fs::remove_all(root, ec);
}

// 0.0.72 より前の .meta (印 modelFront が無い): 右手系は「前後を反転」を入れ替えて、前と同じ見た目のまま。
RM_TEST(Asset_ModelFrontMigration) {
    // 新しい .meta には印が付き、設定を書いた .meta にも付く。
    const auto fresh = json::Parse(asset::MetaText("", "0123456789abcdef0123456789abcdef"));
    CHECK(fresh && !fresh->Get(asset::kModelFrontKey).IsNull());
    const auto written = json::Parse(asset::MetaWithImport(R"({"guid":"0123456789abcdef0123456789abcdef"})", json::Value::MakeObject()));
    CHECK(written && !written->Get(asset::kModelFrontKey).IsNull());
    const auto kept = json::Parse(asset::MetaText(R"({"guid":"x","import":{}})", "0123456789abcdef0123456789abcdef"));
    CHECK(kept && kept->Get(asset::kModelFrontKey).IsNull());  // (前からある .meta には足さない: 読み方が変わる)
    // 入れ替える: 自動 (書いていない)・Y が上・右手系・Z が上・右手系。左手系と細かく指定はそのまま。
    json::Value imp = json::Value::MakeObject();
    CHECK(asset::MigrateModelFront(imp) && imp.Get("turnAround").AsBool());
    imp = json::Value::MakeObject();
    imp.Set("axes", json::Value(std::string("ZUpRight")));
    imp.Set("turnAround", json::Value(true));
    CHECK(asset::MigrateModelFront(imp) && !imp.Get("turnAround").AsBool());
    imp.Set("axes", json::Value(std::string("YUpLeft")));
    CHECK(!asset::MigrateModelFront(imp) && !imp.Get("turnAround").AsBool());
    // 入れ替えた設定で読んだ形 = 前の読み方 (奥を反転) の形: 見た目もルートの動きも同じ。
    for (const asset::ModelAxes axes : {asset::ModelAxes::YUpRight, asset::ModelAxes::ZUpRight}) {
        asset::ModelImport now;
        now.axes = axes;
        space3d::ModelBasis before = space3d::BasisOf(now);
        before.depth = {-before.depth.x, -before.depth.y, -before.depth.z};  // (前の読み方)
        space3d::MeshData a, b;
        a.vertices.push_back({{1, 2, 3}, {0, 0, 1}, {0, 0}});
        b = a;
        space3d::ApplyModelImport(a, before, false, 1.f);
        space3d::ApplyModelImport(b, space3d::BasisOf(now), true, 1.f);
        CHECK(std::fabs(a.vertices[0].position.x - b.vertices[0].position.x) < 1e-5f && std::fabs(a.vertices[0].position.y - b.vertices[0].position.y) < 1e-5f &&
              std::fabs(a.vertices[0].position.z - b.vertices[0].position.z) < 1e-5f);
    }
}

RM_TEST(Asset_ModelImportApplied) {
    // モデルの座標系をこのエンジン (Y が上・左手系: 右・上・奥が +) へ。右手系は左右 (X) で写し、三角形を裏返す
    // (作ったソフトの前がこのエンジンの前 +Z に。0.0.72 から)。
    auto one = [](Vec3 p, Vec3 n) {
        space3d::MeshData m;
        m.vertices.push_back({p, n, {0, 0}});
        m.vertices.push_back({{0, 0, 0}, {0, 1, 0}, {0, 0}});
        m.vertices.push_back({{0, 0, 0}, {0, 1, 0}, {0, 0}});
        m.indices = {0, 1, 2};
        space3d::ComputeBounds(m);
        return m;
    };
    auto same = [](Vec3 a, Vec3 b) { return std::fabs(a.x - b.x) < 1e-5f && std::fabs(a.y - b.y) < 1e-5f && std::fabs(a.z - b.z) < 1e-5f; };
    asset::ModelImport imp;
    // 自動 / Y が上・右手系 (glTF): 前 (+Z) はそのまま前、X だけ反転、三角形は裏返す。
    space3d::MeshData m = one({1, 2, 3}, {0, 0, 1});
    space3d::ApplyModelImport(m, space3d::BasisOf(imp), false, 1.f);
    CHECK(same(m.vertices[0].position, {-1, 2, 3}) && same(m.vertices[0].normal, {0, 0, 1}) && m.indices[1] == 2 && m.indices[2] == 1);
    // Z が上・右手系 (Blender): 上の Z が Y に、Blender の前 (-Y) は前 (+Z) に。2 倍。
    imp.axes = asset::ModelAxes::ZUpRight;
    m = one({1, 2, 3}, {0, -1, 0});
    space3d::ApplyModelImport(m, space3d::BasisOf(imp), false, 2.f);
    CHECK(same(m.vertices[0].position, {-2, 6, -4}) && same(m.vertices[0].normal, {0, 0, 1}));
    CHECK(m.max.y == 6 && m.min.z == -4);
    // Z が上・左手系 (Unreal: X が前、Y が右): 前は奥 (+Z)、右は右。裏返さない。
    imp.axes = asset::ModelAxes::ZUpLeft;
    m = one({1, 2, 3}, {1, 0, 0});
    space3d::ApplyModelImport(m, space3d::BasisOf(imp), false, 1.f);
    CHECK(same(m.vertices[0].position, {2, 3, 1}) && same(m.vertices[0].normal, {0, 0, 1}) && m.indices[1] == 1);
    // Y が上・左手系 (Unity・このエンジン): そのまま。前後の反転: Y のまわりに 180 度。
    imp.axes = asset::ModelAxes::YUpLeft;
    m = one({1, 2, 3}, {0, 0, 1});
    space3d::ApplyModelImport(m, space3d::BasisOf(imp), true, 1.f);
    CHECK(same(m.vertices[0].position, {-1, 2, -3}) && same(m.vertices[0].normal, {0, 0, -1}) && m.indices[1] == 1);
    // 細かく指定: 上 +Z、奥 +Y、右手系 (0.0.72 より前の Blender の読み方)。上と奥が同じ向きなら +Y と -Z。
    imp.axes = asset::ModelAxes::Custom;
    imp.upAxis = asset::AxisDir::PosZ;
    imp.depthAxis = asset::AxisDir::PosY;
    imp.leftHanded = false;
    m = one({1, 2, 3}, {0, 0, 1});
    space3d::ApplyModelImport(m, space3d::BasisOf(imp), false, 1.f);
    CHECK(same(m.vertices[0].position, {1, 3, 2}));
    imp.depthAxis = asset::AxisDir::NegZ;
    m = one({1, 2, 3}, {0, 0, 1});
    space3d::ApplyModelImport(m, space3d::BasisOf(imp), false, 1.f);
    CHECK(same(m.vertices[0].position, {1, 2, -3}));
    // 単位: m・cm・mm (自動は FBX がファイルの単位で m にしてある)。
    CHECK(space3d::UnitOf(asset::ModelUnit::Auto) == 1.f && space3d::UnitOf(asset::ModelUnit::Centimeter) == 0.01f && space3d::UnitOf(asset::ModelUnit::Millimeter) == 0.001f);
}

// --- 読めない .meta と、エディターの外で作ったコピー ------------------------------

namespace {
// 2 つの ID を囲む git の衝突マーク (このファイルの行頭にマークが来ないよう、ここで組み立てて書いている)。
std::string ConflictText() {
    const std::string lt(7, '<'), eq(7, '='), gt(7, '>');
    return lt + " HEAD\n{\"guid\": \"0000000000000abc0000000000000001\"}\n" + eq + "\n{\"guid\": \"0000000000000abc0000000000000002\"}\n" + gt +
           " other\n";
}
}  // namespace

RM_TEST(Asset_ReadMeta_OkDamagedUnreadable) {
    const MetaInfo ok = ReadMeta(R"({"guid": "0000000000000abc0000000000000001", "name": "a.png"})");
    CHECK(ok.state == MetaState::Ok && ok.guid == G(1) && ok.name == "a.png");
    // カンマが 1 つ多い: JSON ではないが、中の 1 つの ID は拾える (ファイルは決して書き直さない)。
    const MetaInfo comma = ReadMeta("{\"guid\": \"0000000000000abc0000000000000002\",}");
    CHECK(comma.state == MetaState::Damaged && comma.guid == G(2));
    CHECK(!GuidInMeta("{\"guid\": \"0000000000000abc0000000000000002\",}"));  // (Ok のものだけが数える)
    // 2 つの ID を持つ git の衝突マーク: どちらか分からない。
    CHECK(ReadMeta(ConflictText()).state == MetaState::Unreadable);
    CHECK(ReadMeta("garbage").state == MetaState::Unreadable);
    CHECK(ReadMeta("{\"memo\": 1}").state == MetaState::Unreadable);  // JSON だが ID がない
    // 名前は ID と一緒に書かれる。ほかのキーは残る。
    const std::string t = MetaText(R"({"guid": "0000000000000abc0000000000000001", "memo": 1})", G(1), "b.png");
    CHECK(ReadMeta(t).name == "b.png" && t.find("\"memo\"") != std::string::npos);
    CHECK(Ignored("a.png.meta.tmp") && Ignored("A.PNG.META.TMP"));
    // ほかのプログラムが保存中の少しの間だけ持つもの (Visual Studio、Office、バックアップ)
    CHECK(Ignored("a.tmp") && Ignored("~RF1a2b.TMP") && Ignored("~$a.docx") && Ignored("a.cpp~"));
    CHECK(!Ignored("a.cpp") && !Ignored("tmp.png") && !Ignored("a~b.png"));
}

RM_TEST(Asset_Reconcile_UnreadableMetaIsNeverReplaced) {
    Counter ids;
    Found locked{"a.png", false, ""};
    locked.meta = MetaState::Unreadable;
    locked.metaProblem = "開けません";
    // 起動時に開いた (前回の走査なし): 読めるようになるまで外す - 新しい ID なし、何も書かない。
    const Plan p = Reconcile({}, std::vector<Found>{locked}, {}, ids);
    CHECK(p.entries.empty() && p.writes.empty() && p.moves.empty());
    CHECK(!p.notes.empty());
    // セッション中: 前回の走査の ID を保つ - やはり何も書かない。
    const std::vector<Entry> before = {{"a.png", G(1), false}};
    const Plan q = Reconcile(before, std::vector<Found>{locked}, {}, ids);
    CHECK(q.entries.size() == 1 && q.entries[0].guid == G(1) && q.writes.empty());
    // 壊れた .meta でも ID が拾えたもの: 使うが、決して書かない。
    Found broken{"b.png", false, G(2)};
    broken.meta = MetaState::Damaged;
    const Plan r = Reconcile({}, std::vector<Found>{broken}, {}, ids);
    CHECK(r.entries.size() == 1 && r.entries[0].guid == G(2) && r.writes.empty());
}

RM_TEST(Asset_Reconcile_CopyDoesNotTakeTheId) {
    Counter ids;
    // エディターを閉じている間にエクスプローラーでコピーした: "X - コピー.png" + .meta のコピー。
    // 先に並ぶ (' ' は '.' より前)。.meta には書き込んだときの名前がある: 元のほうが ID を保つ。
    Found copy{"X - コピー.png", false, G(1)};
    copy.meta = MetaState::Ok;
    copy.metaName = "X.png";
    Found original{"X.png", false, G(1)};
    original.meta = MetaState::Ok;
    original.metaName = "X.png";
    const Plan p = Reconcile({}, std::vector<Found>{copy, original}, {}, ids);
    CHECK(At(p, "X.png")->guid == G(1));
    CHECK(At(p, "X - コピー.png")->guid != G(1));
    CHECK(p.writes.size() == 1 && p.writes[0].path == "X - コピー.png" && p.writes[0].name == "X - コピー.png");
    // 名前を書く前の .meta: 先に作られたほうが元 (コピーは新しく作る)。
    copy.metaName = original.metaName = "";
    copy.metaCreated = 2000;
    original.metaCreated = 1000;
    const Plan q = Reconcile({}, std::vector<Found>{copy, original}, {}, ids);
    CHECK(At(q, "X.png")->guid == G(1));
    // 区別するものがない: 最初のもの。推測だという注記を付ける。
    copy.metaCreated = original.metaCreated = 0;
    const Plan r = Reconcile({}, std::vector<Found>{copy, original}, {}, ids);
    CHECK(At(r, "X - コピー.png")->guid == G(1) && !r.notes.empty());
    // .meta が壊れているコピーには自分の ID を付けられない: 外し、その .meta には触らない。
    copy.meta = MetaState::Damaged;
    copy.metaName = "";
    original.metaName = "X.png";
    const Plan s = Reconcile({}, std::vector<Found>{copy, original}, {}, ids);
    CHECK(At(s, "X.png")->guid == G(1) && !At(s, "X - コピー.png") && s.writes.empty());
}

RM_TEST(Asset_FilesOnDisk_BrokenAndLockedMetaStay) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / L"rm_asset_safety" / L"Assets";
    fs::remove_all(root.parent_path(), ec);
    fs::create_directories(root, ec);
    auto write = [](const fs::path& p, const std::string& text) { std::ofstream(p, std::ios::binary) << text; };
    auto read = [](const fs::path& p) {
        std::ifstream f(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    };
    // カンマが 1 つ多い .meta と、git の衝突マークがある .meta。
    const std::string commaText = "{\"guid\": \"0000000000000abc0000000000000007\", \"memo\": 1,}";
    const std::string conflictText = ConflictText();
    write(root / L"a.png", "a");
    write(root / L"a.png.meta", commaText);
    write(root / L"b.png", "b");
    write(root / L"b.png.meta", conflictText);
    write(root / L"c.png.meta.tmp", "left by a failed write");
    std::vector<std::string> notes;
    const std::vector<Entry> first = Update(root, {}, notes);
    CHECK(first.size() == 1 && first[0].path == "a.png" && first[0].guid == G(7));  // b は待つ。.tmp はアセットではない
    CHECK(read(root / L"a.png.meta") == commaText);  // 上書きしない
    CHECK(read(root / L"b.png.meta") == conflictText);
    CHECK(!notes.empty());

    // 手で直した: b には、そこに書かれた ID がまた付く。
    write(root / L"b.png.meta", "{\"guid\": \"0000000000000abc0000000000000002\"}");
    const std::vector<Entry> second = Update(root, first, notes);
    CHECK(second.size() == 2);

    // ほかのプログラムが開いたままの .meta (共有なし): 前回の走査の ID は保ち、
    // .meta は上書きしない。
    const fs::path bMeta = root / L"b.png.meta";
    HANDLE h = CreateFileW(bMeta.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    const std::vector<Entry> third = Update(root, second, notes);
    bool kept = false;
    for (const Entry& e : third) kept |= e.path == "b.png" && e.guid == G(2);
    CHECK(kept);
    // 持たれている間に起動時に開いた: 外す (新しい ID は付けない)。
    const std::vector<Entry> fresh = Update(root, {}, notes);
    CHECK(fresh.size() == 1);
    CloseHandle(h);
    CHECK(read(bMeta) == "{\"guid\": \"0000000000000abc0000000000000002\"}");
    // 取り込みの設定も、壊れた .meta には書かない。
    CHECK(!WriteImportJson(root / L"a.png", json::Value::MakeObject()));
    CHECK(read(root / L"a.png.meta") == commaText);
    fs::remove_all(root.parent_path(), ec);
}

RM_TEST(Asset_FilesOnDisk_CopiedWhileClosed) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / L"rm_asset_copy" / L"Assets";
    fs::remove_all(root.parent_path(), ec);
    fs::create_directories(root, ec);
    std::ofstream(root / L"X.png", std::ios::binary) << "x";
    std::vector<std::string> notes;
    const std::vector<Entry> first = Update(root, {}, notes);
    CHECK(first.size() == 1);
    const std::string id = first[0].guid;
    // エディターは閉じている。エクスプローラーがファイルとその .meta をコピーする。
    fs::copy_file(root / L"X.png", root / L"X - コピー.png", ec);
    fs::copy_file(root / L"X.png.meta", root / L"X - コピー.png.meta", ec);
    const std::vector<Entry> second = Update(root, {}, notes);  // もう一度開いた: 前回の走査なし
    std::string original, copy;
    for (const Entry& e : second) (e.path == "X.png" ? original : copy) = e.guid;
    CHECK(original == id);
    CHECK(IsGuid(copy) && copy != id);
    // エディターで名前を変えた: .meta に新しい名前が書かれる。
    fs::rename(root / L"X.png", root / L"Y.png", ec);
    fs::rename(root / L"X.png.meta", root / L"Y.png.meta", ec);
    CHECK(RecordName(root / L"Y.png"));
    std::string text;
    {
        std::ifstream m(root / L"Y.png.meta", std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(m), std::istreambuf_iterator<char>());
    }
    CHECK(ReadMeta(text).name == "Y.png" && ReadMeta(text).guid == id);
    fs::remove_all(root.parent_path(), ec);
}

// --- 大きなフォルダ ----------------------------------------------------------------

RM_TEST(Asset_Reconcile_BigFolderIsFast) {
    // 100 フォルダに 20,000 ファイル: 18,000 は .meta あり、1,000 は .meta なしで動かした (孤児が
    // 残る)、1,000 は新しい。それと前回の走査の ID。時間は数に比例し、その 2 乗にはならない。
    Counter ids;
    std::vector<Found> found;
    std::vector<Orphan> orphans;
    std::vector<Entry> before;
    for (int i = 0; i < 20000; ++i) {
        const std::string folder = std::format("F{}", i % 100);
        Found f{std::format("{}/file{}.png", folder, i), false, ""};
        if (i < 18000) {
            f.metaGuid = G(static_cast<uint64_t>(i + 1));
            f.meta = MetaState::Ok;
            before.push_back({f.path, f.metaGuid, false});
        } else if (i < 19000) {
            // 別のフォルダからここに動かした、.meta は残してきた
            const std::string old = std::format("Old{}/file{}.png", i % 100, i);
            orphans.push_back({old, G(static_cast<uint64_t>(i + 1))});
            before.push_back({old, G(static_cast<uint64_t>(i + 1)), false});
        }
        found.push_back(std::move(f));
    }
    const auto start = std::chrono::steady_clock::now();
    const Plan p = Reconcile(before, found, orphans, ids);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    CHECK(seconds < 5.0);
    CHECK(p.entries.size() == 20000);
    CHECK(p.moves.size() == 1000);  // 動いたものはすべて ID を保った
    CHECK(At(p, "F50/file18050.png")->guid == G(18051));
    // 同じものの DisplayOrder: フォルダが先、そのあと名前順。
    const auto t2 = std::chrono::steady_clock::now();
    const std::vector<size_t> order = DisplayOrder(p.entries);
    CHECK(order.size() == 20000);
    CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - t2).count() < 5.0);
}

RM_TEST(Asset_ScanReadsOnlyChangedMeta) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / L"rm_asset_cache" / L"Assets";
    fs::remove_all(root.parent_path(), ec);
    fs::create_directories(root, ec);
    for (int i = 0; i < 50; ++i) std::ofstream(root / std::format(L"f{}.png", i), std::ios::binary) << "x";
    MetaCache cache;
    std::vector<std::string> notes;
    bool wrote = false;
    const std::vector<Entry> first = Update(root, {}, notes, &cache, &wrote);
    CHECK(first.size() == 50 && wrote);  // ID が書かれた
    // もう一度走査した: 書いた .meta は 1 回読まれる (キャッシュには新しいので) ...
    const std::vector<Entry> second = Update(root, first, notes, &cache, &wrote);
    CHECK(second == first && !wrote);
    // ... そのあとは 0 回 - 何も変わっていない。
    const std::vector<Entry> third = Update(root, second, notes, &cache, &wrote);
    CHECK(third == first && cache.reads == 0);
    // .meta が 1 つ変わった (取り込みの設定): それだけが読まれる。
    json::Value imp = json::Value::MakeObject();
    imp.Set("sharp", true);
    CHECK(WriteImportJson(root / L"f7.png", imp));
    Update(root, third, notes, &cache, &wrote);
    CHECK(cache.reads == 1);
    // ファイルが消えた: その .meta はもう保たない。
    fs::remove(root / L"f3.png", ec);
    fs::remove(root / L"f3.png.meta", ec);
    const std::vector<Entry> fourth = Update(root, third, notes, &cache, &wrote);
    CHECK(fourth.size() == 49 && cache.byPath.size() == 49);
    fs::remove_all(root.parent_path(), ec);
}

// --- Worker でフォルダを走査する -----------------------------------------------------

RM_TEST(Asset_LookNumber_OnlyTheNewestCounts) {
    LookNumber looks;
    const uint64_t a = looks.Next();
    CHECK(looks.Current(a));
    const uint64_t b = looks.Next();  // もう一度頼んだ (またはエディターが何かの名前を変えた)
    CHECK(!looks.Current(a) && looks.Current(b) && looks.Now() == b);
}

RM_TEST(Asset_Look_WritesNothingAndStops) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / L"rm_asset_look" / L"Assets";
    fs::remove_all(root.parent_path(), ec);
    fs::create_directories(root, ec);
    for (int i = 0; i < 600; ++i) std::ofstream(root / std::format(L"f{}.png", i), std::ios::binary) << "x";
    // 走査は計画を立てるだけ: 新しい ID は計画に入るが、.meta はまだ書かない。
    MetaCache cache;
    bool stopped = true;
    const Plan plan = Look(root, {}, &cache, {}, &stopped);
    CHECK(!stopped && plan.entries.size() == 600 && plan.writes.size() == 600);
    CHECK(!fs::exists(root / L"f0.png.meta"));
    // ID を持つスレッドがそれを書く。
    std::vector<std::string> errors;
    ApplyPlan(root, plan, errors);
    CHECK(errors.empty() && fs::exists(root / L"f0.png.meta"));
    // 止めるよう頼んだ: 途中で終わり、使えるものはない。
    std::stop_source source;
    source.request_stop();
    const Plan none = Look(root, plan.entries, &cache, source.get_token(), &stopped);
    CHECK(stopped && none.entries.empty() && none.writes.empty());
    CHECK(ScanFolder(root, nullptr, source.get_token()).stopped);
    fs::remove_all(root.parent_path(), ec);
}

RM_TEST(Asset_LookOnWorker_OvertakenResultIsDropped) {
    // AssetLibrary と同じ: 走査は Worker で走り、計画は UI スレッドに戻ってきて、
    // 番号が最新のときだけ使われる。
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / L"rm_asset_look_worker" / L"Assets";
    fs::remove_all(root.parent_path(), ec);
    fs::create_directories(root, ec);
    std::ofstream(root / L"a.png", std::ios::binary) << "a";
    rm::editor::SetUiThread();
    rm::editor::Worker worker;
    LookNumber looks;
    std::vector<Entry> applied;
    int arrived = 0;
    auto ask = [&] {
        const uint64_t number = looks.Next();
        worker.Run([&, number, root](std::stop_token stop, const rm::editor::Worker::Post& post) {
            bool stopped = false;
            Plan plan = Look(root, {}, nullptr, stop, &stopped);
            if (stopped) return;
            post([&, number, plan = std::move(plan)] {
                ++arrived;
                if (looks.Current(number)) applied = plan.entries;  // (そうでなければ: 追い越された - 捨てる)
            });
        });
    };
    auto pump = [&](auto done) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < end && !done()) {
            rm::editor::RunPostedToUi();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return done();
    };
    // 走査の最中にエディターがフォルダを変えた (新しい番号、新しい走査はまだない): 走査の
    // 結果は届くが、使わない。
    ask();
    looks.Next();
    CHECK(pump([&] { return arrived == 1; }));
    CHECK(applied.empty());
    // 変更のあとに頼んだ走査は使われる - しかも今のフォルダの姿を見る。
    std::ofstream(root / L"b.png", std::ios::binary) << "b";
    ask();
    CHECK(pump([&] { return !applied.empty(); }));
    CHECK(applied.size() == 2);
    // 続けて 2 つ頼んだ: 最新のものだけが使われる (Worker も最初のものを捨てる)。
    applied.clear();
    std::ofstream(root / L"c.png", std::ios::binary) << "c";
    ask();
    ask();
    CHECK(pump([&] { return !applied.empty() && !worker.Busy(); }));
    CHECK(applied.size() == 3);
    worker.Stop();
    fs::remove_all(root.parent_path(), ec);
}

RM_TEST(Asset_Look_CaseOfANameDoesNotCount) {
    // エディターの外で大文字小文字だけ名前を変えた (tree.png -> Tree.png): Windows には 1 つのファイルに
    // 見え、その .meta (tree.png.meta) は今も自分のもの - ID は保ち、何も上書きしない。
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / L"rm_asset_case" / L"Assets";
    fs::remove_all(root.parent_path(), ec);
    fs::create_directories(root, ec);
    std::ofstream(root / L"Tree.png", std::ios::binary) << "x";
    const std::string guid = "0123456789abcdef0123456789abcdef";
    std::ofstream(root / L"tree.png.meta", std::ios::binary) << MetaText({}, guid);
    const Plan plan = Look(root, {}, nullptr, {}, nullptr);
    CHECK(plan.entries.size() == 1 && plan.entries[0].guid == guid && plan.writes.empty());
    std::vector<std::string> errors;
    ApplyPlan(root, plan, errors);
    std::ifstream in(root / L"tree.png.meta", std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CHECK(GuidInMeta(text) == guid);
    CHECK(FoldCase(L"Tree.PNG.meta") == FoldCase(L"tree.png.META"));
    in.close();
    // .meta が消えたアセットの取り込みの設定: その ID でもう一度作る (失われない)。
    fs::remove(root / L"tree.png.meta", ec);
    json::Value imp = json::Value::MakeObject();
    imp.Set("scale", 2.0);
    CHECK(!WriteImportJson(root / L"Tree.png", imp));  // (ID を渡さない: ID なしでは決して作らない)
    CHECK(WriteImportJson(root / L"Tree.png", imp, guid));
    CHECK(ReadImportJson(root / L"Tree.png").Get("scale").AsDouble() == 2.0);
    std::ifstream again(root / L"Tree.png.meta", std::ios::binary);
    CHECK(GuidInMeta(std::string{std::istreambuf_iterator<char>(again), std::istreambuf_iterator<char>()}) == guid);
    again.close();
    fs::remove_all(root.parent_path(), ec);
}

RM_TEST(Asset_Grid) {
    using namespace rm::editor;
    // 並べ方: 幅に入るだけ列を作り、左上から右へ。タイルの間や外は何も無い。
    const AssetGridMetrics m = MeasureAssetGrid(8 * 2 + 84 * 3 + 6 * 2 + 10, 64);  // 3 列ちょうど (+ 少し)
    CHECK(m.tileW == 84 && m.columns == 3);
    CHECK(MeasureAssetGrid(10, 64).columns == 1);  // 狭くても 1 列
    const rm::ui::Rect t4 = AssetTileRect(m, 0, 0, 4);  // 2 行目の 2 つ目
    CHECK(t4.x == 8 + 90 && t4.y == 8 + m.tileH + 6);
    CHECK(AssetTileAt(m, 0, 0, 5, t4.x + 1, t4.y + 1) == 4);
    CHECK(AssetTileAt(m, 0, 0, 4, t4.x + 1, t4.y + 1) == -1);  // 4 個しか無い
    CHECK(AssetTileAt(m, 0, 0, 5, 8 + 84 + 2, 10) == -1);      // タイルの間
    CHECK(AssetGridHeight(m, 0) == 16 && AssetGridHeight(m, 4) == 16 + m.tileH * 2 + 6);
    // フォルダーの直下だけ (並びはそのまま)。検索は全体から、名前で。
    const std::vector<rm::asset::Entry> entries = {
        {"Models", "a", true}, {"Models/robot.glb", "b", false}, {"Models/Old", "c", true}, {"Models/Old/robot2.glb", "d", false}, {"logo.png", "e", false}};
    const std::vector<size_t> order = {0, 2, 3, 1, 4};
    CHECK(AssetsInFolder(entries, order, "") == std::vector<size_t>({0, 4}));
    CHECK(AssetsInFolder(entries, order, "Models") == std::vector<size_t>({2, 1}));
    CHECK(AssetsMatching(entries, order, "ROBOT") == std::vector<size_t>({3, 1}));
    CHECK(AssetsMatching(entries, order, "").empty());
    // パンくずリストの段。
    CHECK(AssetFolderSteps("Models/Old") == std::vector<std::string>({"Models", "Models/Old"}));
    CHECK(AssetFolderSteps("").empty());
}

#include "rm_engine/paths/editor/PointDrag.h"

#include "base/Log.h"
#include "core/reflect/Data.h"

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>

namespace rm::path {

namespace {

// 部品「道」の欄「点」(Undo は点の並び全体を 1 つの欄として積む)。
std::optional<size_t> PointsField() {
    const auto fields = reflect::TypeOf<Path>().fields;
    for (size_t i = 0; i < fields.size(); ++i) {
        if (fields[i].name == std::string_view("points")) return i;
    }
    return std::nullopt;
}

}  // namespace

Path* PointDrag::Target() const {
    if (!resolve_) return nullptr;
    return static_cast<Path*>(resolve_().object);
}

json::Value PointDrag::Points() const {
    const auto index = PointsField();
    const reflect::EditTarget t = resolve_ ? resolve_() : reflect::EditTarget{};
    if (!index || !t.object) return {};
    return reflect::SaveField(reflect::TypeOf<Path>().fields[*index], t.object, t.unknowns);
}

bool PointDrag::Begin(game_production::SceneViewHost& host, int pathEntity, int point, std::optional<std::pair<int, PathPoint>> insert) {
    End();
    if (host.playing || !PointsField()) return false;
    resolve_ = host.component(pathEntity, reflect::TypeOf<Path>().name);
    Path* path = Target();
    if (!path) {
        resolve_ = nullptr;
        return false;
    }
    before_ = Points();
    if (insert) {
        const size_t at = static_cast<size_t>(std::clamp(insert->first, 0, static_cast<int>(path->points.size())));
        path->points.insert(path->points.begin() + static_cast<std::ptrdiff_t>(at), insert->second);
        point = static_cast<int>(at);
    }
    if (point < 0 || static_cast<size_t>(point) >= path->points.size()) {
        Cancel();
        return false;
    }
    active_ = true;
    entity_ = pathEntity;
    point_ = point;
    inserted_ = insert.has_value();
    last_ = Points();
    changes_ = host.host.History().Changes();
    return true;
}

bool PointDrag::Move(game_production::SceneViewHost& host, const Vec3& local) {
    if (!active_) return false;
    Path* path = Target();
    if (!path || host.host.History().Changes() != changes_ || static_cast<size_t>(point_) >= path->points.size()) {
        // ドラッグ中に Undo / Redo があった: このドラッグが書いたままなら元に戻し、何も積まない。
        if (path && Points() == last_) Cancel();
        End();
        log::Info("道の点のドラッグ中に元に戻す / やり直しがあったので、ドラッグをやめました");
        return false;
    }
    path->points[static_cast<size_t>(point_)].position = local;
    last_ = Points();
    return true;
}

void PointDrag::Commit(game_production::SceneViewHost& host) {
    if (!active_) return;
    const auto index = PointsField();
    json::Value after = Points();
    if (index && Target() && after != before_) {
        const char* label = inserted_ ? "道の点を足す" : "道の点を動かす";
        host.host.History().Push(std::make_unique<reflect::SetFieldCommand>(reflect::TypeOf<Path>(), reflect::FieldPath{*index}, before_,
                                                                           std::move(after), resolve_, label),
                                 true);  // (ドラッグ中にもう入れてある)
    }
    End();
}

void PointDrag::Cancel() {
    const auto index = PointsField();
    const reflect::EditTarget t = resolve_ ? resolve_() : reflect::EditTarget{};
    if (index && t.object && !before_.IsNull()) {
        reflect::LoadField(reflect::TypeOf<Path>().fields[*index], t.object, before_, t.unknowns, nullptr);
    }
    End();
}

void PointDrag::End() {
    active_ = false;
    entity_ = 0;
    point_ = -1;
    inserted_ = false;
    resolve_ = nullptr;
    before_ = {};
    last_ = {};
}

}  // namespace rm::path

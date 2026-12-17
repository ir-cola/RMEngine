// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: レース)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "RaceGame.h"

#include "RaceCar.h"
#include "RM3D.h"
#include "RMUI.h"
#include "RMVehicle.h"

#include <cmath>
#include <format>

namespace rm::race {

void RaceGame::BeginPlay(rm::Entity) {
    time = 0;
    state = 0;
    shown = -2;
    points.clear();
    if (checkpoints.id != 0) {
        for (const rm::Entity& c : rm::Entity(checkpoints).Children()) points.push_back(rm::Transform3D(c).WorldPosition());
    }
    cars = rm::FindAllWithTag("RaceCar");
    playerIndex = -1;
    for (size_t i = 0; i < cars.size(); ++i) {
        RaceCar* car = cars[i].GetScript<RaceCar>();
        if (!car) continue;
        car->points = points;
        car->progress = Progress{};
        car->mode = 0;
        if (playerIndex < 0 && ((player.id != 0 && cars[i].id == player.id) || (player.id == 0 && !car->cpu))) {
            playerIndex = static_cast<int>(i);
        }
    }
    lapStart.assign(cars.size(), 0.0f);
    finishAt.assign(cars.size(), -1.0f);
    lapTimes.clear();
    best = rm::Ghost::Exists(ghostName) ? rm::Ghost::Length(ghostName) : 0.0f;
    if (ghostCar.id != 0) rm::Entity(ghostCar).SetActive(false);
    if (resultText.id != 0) rm::UI::SetText(rm::Entity(resultText), "");
    if (points.size() < 2) rm::Log::Error(std::format("レース: チェックポイントが {} 個です (2 個より多く要ります)", points.size()));
    rm::Log::Info(std::format("レース: 始めました (車 {} 台・{} 周・チェックポイント {} 個)", cars.size(), laps, points.size()));
    UpdateTexts();
}

void RaceGame::StartGhost() {
    if (playerIndex < 0) return;
    rm::Ghost::Record(cars[static_cast<size_t>(playerIndex)]);
    if (ghostCar.id == 0) return;
    const rm::Entity g(ghostCar);
    const bool has = rm::Ghost::Exists(ghostName);
    g.SetActive(has);
    if (has) rm::Ghost::Play(g, ghostName);
}

void RaceGame::LapDone(int i, float lapTime) {
    if (i != playerIndex) return;
    lapTimes.push_back(lapTime);
    const rm::Entity car = cars[static_cast<size_t>(i)];
    if (best <= 0 || lapTime < best) {
        best = lapTime;
        rm::Ghost::Save(car, ghostName);
        rm::Log::Info(std::format("レース: ベストラップ {} (周 {})", TimeText(lapTime), lapTimes.size()));
    } else {
        rm::Log::Info(std::format("レース: 周 {} のラップ {}", lapTimes.size(), TimeText(lapTime)));
    }
}

void RaceGame::Finish(int i) {
    finishAt[static_cast<size_t>(i)] = RaceTime();
    RaceCar* car = cars[static_cast<size_t>(i)].GetScript<RaceCar>();
    if (car) car->mode = 2;
    if (i == playerIndex) {
        state = 2;
        endTime = 0;
        const int place = Place(Runners(), i);
        rm::Log::Info(std::format("レース: ゴールしました ({}・合計 {})", PlaceText(place), TimeText(RaceTime())));
        if (messageText.id != 0) rm::UI::SetText(rm::Entity(messageText), std::format("FINISH!  {}", PlaceText(place)));
        if (ghostCar.id != 0) rm::Ghost::Stop(rm::Entity(ghostCar));
        rm::Ghost::Stop(cars[static_cast<size_t>(i)]);
    } else if (car) {
        rm::Log::Info(std::format("レース: 「{}」がゴールしました ({})", car->name, TimeText(RaceTime())));
    }
}

std::vector<Runner> RaceGame::Runners() const {
    std::vector<Runner> r(cars.size());
    const int count = static_cast<int>(points.size());
    for (size_t i = 0; i < cars.size(); ++i) {
        const RaceCar* car = cars[i].GetScript<RaceCar>();
        if (!car || count == 0) continue;
        r[i].finished = finishAt[i] >= 0;
        r[i].finishTime = finishAt[i];
        const Vec3 at = rm::Transform3D(cars[i]).WorldPosition();
        const Vec3 next = points[static_cast<size_t>(car->progress.next)];
        const Vec3 prev = points[static_cast<size_t>((car->progress.next + count - 1) % count)];
        r[i].score = Score(car->progress, FlatDistance(at, next), FlatDistance(prev, next));
    }
    return r;
}

void RaceGame::ShowResults() {
    if (resultText.id == 0) return;
    const std::vector<Runner> r = Runners();
    const std::vector<int> order = Order(r);
    std::string text;
    for (size_t k = 0; k < order.size(); ++k) {
        const size_t i = static_cast<size_t>(order[k]);
        const RaceCar* car = cars[i].GetScript<RaceCar>();
        const std::string when = r[i].finished ? TimeText(r[i].finishTime) : std::string("--:--.--");
        text += std::format("{}  {}  {}\n", PlaceText(static_cast<int>(k) + 1), car ? car->name : std::string("?"), when);
    }
    for (size_t l = 0; l < lapTimes.size(); ++l) text += std::format("\nLAP {}  {}", l + 1, TimeText(lapTimes[l]));
    rm::UI::SetText(rm::Entity(resultText), text);
}

void RaceGame::UpdateTexts() {
    const RaceCar* me = playerIndex >= 0 ? cars[static_cast<size_t>(playerIndex)].GetScript<RaceCar>() : nullptr;
    const float race = RaceTime() > 0 ? RaceTime() : 0.0f;
    if (lapText.id != 0 && me) {
        const int lap = me->progress.lap > laps ? laps : me->progress.lap;
        rm::UI::SetText(rm::Entity(lapText), std::format("LAP {}/{}", lap, laps));
    }
    if (timeText.id != 0 && state != 2) {
        const float lapNow = playerIndex >= 0 && state == 1 ? race - lapStart[static_cast<size_t>(playerIndex)] : 0.0f;
        rm::UI::SetText(rm::Entity(timeText), std::format("TIME {}\nLAP  {}", TimeText(race), TimeText(lapNow)));
    }
    if (bestText.id != 0) rm::UI::SetText(rm::Entity(bestText), best > 0 ? std::format("BEST {}", TimeText(best)) : std::string("BEST --:--.--"));
    if (placeText.id != 0 && playerIndex >= 0) {
        rm::UI::SetText(rm::Entity(placeText), std::format("{} / {}", PlaceText(Place(Runners(), playerIndex)), cars.size()));
    }
    if (speedText.id != 0 && playerIndex >= 0) {
        const float v = rm::Vehicle::GetState(cars[static_cast<size_t>(playerIndex)]).speed;
        rm::UI::SetText(rm::Entity(speedText), std::format("{} km/h", static_cast<int>(std::lround(std::fabs(v) * 3.6f))));
    }
}

void RaceGame::Tick(rm::Entity, float dt) {
    time += dt;
    // スタートの数え。
    const int c = Countdown(time, countdown);
    if (c != shown) {
        shown = c;
        if (messageText.id != 0 && state != 2) rm::UI::SetText(rm::Entity(messageText), c > 0 ? std::to_string(c) : c == 0 ? std::string("GO!") : std::string());
    }
    if (state == 0 && time >= countdown) {
        state = 1;
        for (const rm::Entity& e : cars) {
            if (RaceCar* car = e.GetScript<RaceCar>()) car->mode = 1;
        }
        StartGhost();
        rm::Log::Info("レース: スタート");
    }
    if (state >= 1 && !points.empty()) {
        const int count = static_cast<int>(points.size());
        for (size_t i = 0; i < cars.size(); ++i) {
            RaceCar* car = cars[i].GetScript<RaceCar>();
            if (!car || finishAt[i] >= 0) continue;
            const Vec3 at = rm::Transform3D(cars[i]).WorldPosition();
            if (!Passed(at, points[static_cast<size_t>(car->progress.next)], passRadius)) continue;
            if (Advance(car->progress, count)) {
                const float lapTime = RaceTime() - lapStart[i];
                lapStart[i] = RaceTime();
                LapDone(static_cast<int>(i), lapTime);
                if (Finished(car->progress, laps)) {
                    Finish(static_cast<int>(i));
                } else if (static_cast<int>(i) == playerIndex) {
                    if (car->progress.lap == laps) rm::Log::Info("レース: ファイナルラップ");
                    StartGhost();
                }
            }
        }
    }
    if (state == 2) {
        endTime += dt;
        ShowResults();
        if (endTime > 1.0f && rm::Input::Pressed(restartAction.c_str())) {
            rm::Log::Info("レース: やり直します");
            rm::Game::LoadScene(rm::Game::SceneIndex());
        }
    }
    UpdateTexts();
}

}  // namespace rm::race

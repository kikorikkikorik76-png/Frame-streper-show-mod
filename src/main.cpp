#include "Buckets.hpp"
#include "Tone.hpp"

#include <Geode/Geode.hpp>
#include <Geode/binding/CheckpointObject.hpp>
#include <Geode/binding/FMODAudioEngine.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/modify/FMODAudioEngine.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <deque>
#include <map>
#include <vector>

using namespace geode::prelude;

namespace {
    constexpr double STEPS_PER_SECOND = 240.0;
    // Сколько шагов после отпускания ещё проигрываем, чтобы увидеть последствия
    constexpr long TAIL = 18;
    // Как далеко назад можно двигать клик
    constexpr long MAX_BACK = 240;
    constexpr long SNAPSHOT_EVERY = 60;
    constexpr size_t SNAPSHOT_KEEP = 5;
    // Сколько миллисекунд за кадр можно тратить на перепроигрыш, только пока игрок мёртв
    constexpr double BUDGET_MS = 12.0;
    constexpr size_t MAX_JOBS = 80;
    constexpr size_t MAX_MARKERS = 300;

    struct Snapshot {
        long step = 0;
        Ref<CheckpointObject> checkpoint;
    };

    struct Event {
        long step = 0;
        bool down = false;
    };

    struct Job {
        Ref<CheckpointObject> checkpoint;
        long snapStep = 0;
        std::vector<Event> events;
        // Номер нажатия в events, которое двигаем
        size_t pressIndex = 0;
        long press = 0;
        long release = 0;
        long minClick = 0;
        // 0 проверка, 1 поиск начала окна, 2 поиск конца окна
        int stage = 0;
        long lo = 0;
        long hi = 0;
        long first = 0;
        Ref<CCDrawNode> marker;
    };

    bool s_sim = false;
    bool s_died = false;

    std::deque<Snapshot> s_snapshots;
    std::vector<Event> s_events;
    long s_lastSnapshot = -1000000;
    std::deque<Job> s_jobs;
    long s_pressStep = 0;
    bool s_pressOpen = false;
    Ref<CCDrawNode> s_pendingMarker;
    std::deque<Ref<CCDrawNode>> s_markers;

    std::array<int, buckets::COUNT> s_counts {};
    int s_invalid = 0;
    int s_fps = 240;

    class Hud : public CCNode {
    public:
        std::array<CCLabelBMFont*, buckets::COUNT> m_counts {};
        CCLabelBMFont* m_note = nullptr;

        static Hud* create() {
            auto ret = new Hud();
            if (ret->init()) {
                ret->autorelease();
                return ret;
            }
            delete ret;
            return nullptr;
        }

        bool init() override {
            if (!CCNode::init()) return false;
            auto size = CCDirector::get()->getWinSize();
            this->setContentSize(size);

            for (int i = 0; i < buckets::COUNT; i++) {
                unsigned char r, g, b;
                buckets::color(i, r, g, b);
                ccColor3B color = { r, g, b };
                // Десять строк на всю высоту экрана
                float y = size.height * (0.94f - 0.052f * static_cast<float>(i));

                auto count = CCLabelBMFont::create("0", "bigFont.fnt");
                count->setAnchorPoint({ 0.f, .5f });
                count->setPosition({ 6.f, y });
                count->setScale(.32f);
                count->setColor(color);
                this->addChild(count);
                m_counts[static_cast<size_t>(i)] = count;

                auto circle = CCDrawNode::create();
                circle->drawCircle({ 0.f, 0.f }, 3.2f, { 0.f, 0.f, 0.f, 0.f }, 1.4f,
                    { color.r / 255.f, color.g / 255.f, color.b / 255.f, 1.f }, 24);
                circle->setPosition({ 44.f, y });
                this->addChild(circle);

                auto range = CCLabelBMFont::create("", "bigFont.fnt");
                range->setAnchorPoint({ 0.f, .5f });
                range->setPosition({ 52.f, y });
                range->setScale(.32f);
                range->setColor(color);
                range->setTag(i + 1);
                this->addChild(range);
            }

            m_note = CCLabelBMFont::create("", "chatFont.fnt");
            m_note->setAnchorPoint({ 0.f, .5f });
            m_note->setPosition({ 6.f, size.height * 0.94f - size.height * 0.052f * 10.f });
            m_note->setScale(.55f);
            m_note->setColor({ 170, 170, 170 });
            this->addChild(m_note);

            this->refresh();
            return true;
        }

        void refresh() {
            for (int i = 0; i < buckets::COUNT; i++) {
                m_counts[static_cast<size_t>(i)]->setString(std::to_string(s_counts[static_cast<size_t>(i)]).c_str());
                if (auto range = static_cast<CCLabelBMFont*>(this->getChildByTag(i + 1))) {
                    range->setString(buckets::label(i, s_fps).c_str());
                }
            }
            m_note->setString(s_invalid > 0 ? fmt::format("{} clicks could not be analysed", s_invalid).c_str() : "");
        }
    };

    Hud* s_hud = nullptr;

    long stepOf(GJBaseGameLayer* layer) {
        return std::lround(layer->m_gameState.m_levelTime * STEPS_PER_SECOND);
    }

    bool shouldRun() {
        return Mod::get()->getSettingValue<bool>("analysis");
    }

    // Один пробный проигрыш: нажатие переносится на кадр click
    bool trial(PlayLayer* layer, Job& job, long click) {
        s_sim = true;
        s_died = false;
        layer->loadFromCheckpoint(job.checkpoint);

        long end = job.release + TAIL;
        for (long step = job.snapStep; step <= end && !s_died; step++) {
            for (size_t i = 0; i < job.events.size(); i++) {
                auto const& event = job.events[i];
                if (event.step != step || i == job.pressIndex) continue;
                layer->handleButton(event.down, 1, true);
            }
            if (step == click) layer->handleButton(true, 1, true);
            layer->processCommands(1.f / static_cast<float>(STEPS_PER_SECOND), false, step == end);
        }
        s_sim = false;
        return !s_died;
    }

    // Один шаг поиска. Возвращает true, когда работа закончена
    bool advance(PlayLayer* layer, Job& job, int& windowSteps) {
        switch (job.stage) {
            case 0: {
                // Настоящий клик обязан пережить проигрыш, иначе проигрыш не совпал с игрой
                if (!trial(layer, job, job.press)) {
                    s_invalid++;
                    windowSteps = 0;
                    return true;
                }
                job.stage = 1;
                job.lo = job.minClick;
                job.hi = job.press;
                return false;
            }
            case 1: {
                if (job.lo < job.hi) {
                    long mid = (job.lo + job.hi) / 2;
                    if (trial(layer, job, mid)) job.hi = mid;
                    else job.lo = mid + 1;
                    return false;
                }
                job.first = job.lo;
                job.stage = 2;
                job.lo = job.press;
                job.hi = job.release - 1;
                return false;
            }
            default: {
                if (job.lo < job.hi) {
                    long mid = (job.lo + job.hi + 1) / 2;
                    if (trial(layer, job, mid)) job.lo = mid;
                    else job.hi = mid - 1;
                    return false;
                }
                windowSteps = static_cast<int>(job.lo - job.first + 1);
                return true;
            }
        }
    }

    void paintMarker(CCDrawNode* marker, ccColor3B color, float alpha) {
        if (!marker) return;
        marker->clear();
        marker->drawCircle({ 0.f, 0.f }, 6.f,
            { color.r / 255.f, color.g / 255.f, color.b / 255.f, alpha * 0.45f }, 1.5f,
            { color.r / 255.f, color.g / 255.f, color.b / 255.f, 1.f }, 24);
    }

    // Серый кружок появляется в момент клика, потом краснеет или зеленеет по сложности
    void dropMarker(PlayLayer* layer) {
        s_pendingMarker = nullptr;
        if (!layer->m_player1 || !layer->m_player1->getParent()) return;
        auto marker = CCDrawNode::create();
        marker->setPosition(layer->m_player1->getPosition());
        paintMarker(marker, { 160, 160, 160 }, 0.6f);
        layer->m_player1->getParent()->addChild(marker, 900);
        s_pendingMarker = marker;
        s_markers.push_back(marker);
        while (s_markers.size() > MAX_MARKERS) {
            if (s_markers.front()->getParent()) s_markers.front()->removeFromParent();
            s_markers.pop_front();
        }
    }

    void finish(Job& job, int windowSteps) {
        if (windowSteps <= 0) {
            if (job.marker && job.marker->getParent()) job.marker->removeFromParent();
            if (s_hud) s_hud->refresh();
            return;
        }
        int index = buckets::indexFor(windowSteps, s_fps);
        {
            unsigned char r, g, b;
            buckets::color(index, r, g, b);
            paintMarker(job.marker, { r, g, b }, 1.f);
        }
        s_counts[static_cast<size_t>(index)]++;
        if (s_hud) s_hud->refresh();

        if (Mod::get()->getSettingValue<bool>("sound")) {
            auto file = tone::path(index);
            if (!file.empty()) {
                float volume = static_cast<float>(Mod::get()->getSettingValue<double>("volume"));
                FMODAudioEngine::get()->playEffect(file, 1.f, 0.f, volume);
            }
        }
    }

    // Клик закончен: собираем работу по его анализу
    void queueJob(long press, long release) {
        // Самый ранний кадр, куда можно сдвинуть клик: после предыдущего события
        long previous = -1000000;
        for (auto const& event : s_events) {
            if (event.step < press) previous = std::max(previous, event.step);
        }
        long minClick = std::max(previous + 1, press - MAX_BACK);

        // Снимок не позже самого раннего кадра
        Snapshot const* chosen = nullptr;
        for (auto const& snap : s_snapshots) {
            if (snap.step <= minClick) chosen = &snap;
        }
        if (!chosen || release <= press) {
            if (s_pendingMarker && s_pendingMarker->getParent()) s_pendingMarker->removeFromParent();
            s_pendingMarker = nullptr;
            return;
        }

        Job job;
        job.marker = s_pendingMarker;
        s_pendingMarker = nullptr;
        job.checkpoint = chosen->checkpoint;
        job.snapStep = chosen->step;
        for (auto const& event : s_events) {
            if (event.step >= chosen->step) job.events.push_back(event);
        }
        job.press = press;
        job.release = release;
        job.minClick = std::max(minClick, chosen->step);
        for (size_t i = 0; i < job.events.size(); i++) {
            if (job.events[i].down && job.events[i].step == press) job.pressIndex = i;
        }
        s_jobs.push_back(std::move(job));
        if (s_jobs.size() > MAX_JOBS) {
            if (s_jobs.front().marker && s_jobs.front().marker->getParent()) s_jobs.front().marker->removeFromParent();
            s_jobs.pop_front();
        }
    }

    // Новая попытка: состояние попытки сбрасываем, очередь анализа остаётся
    void resetRun() {
        s_snapshots.clear();
        s_events.clear();
        s_lastSnapshot = -1000000;
        s_pressOpen = false;
        s_pendingMarker = nullptr;
    }

    void resetAll() {
        resetRun();
        s_jobs.clear();
        s_markers.clear();
    }
}

class $modify(KKFrameLayer, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        auto layer = PlayLayer::get();
        if (s_sim || !layer || static_cast<GJBaseGameLayer*>(layer) != this || button != 1 || !isPlayer1 || !shouldRun()) {
            GJBaseGameLayer::handleButton(down, button, isPlayer1);
            return;
        }

        long step = stepOf(this);
        s_events.push_back({ step, down });
        if (s_events.size() > 64) s_events.erase(s_events.begin(), s_events.begin() + 32);

        if (down) {
            s_pressStep = step;
            s_pressOpen = true;
            dropMarker(layer);
        } else if (s_pressOpen) {
            s_pressOpen = false;
            queueJob(s_pressStep, step);
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }
};

class $modify(KKFramePlay, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        s_counts.fill(0);
        s_invalid = 0;
        s_fps = static_cast<int>(Mod::get()->getSettingValue<int64_t>("fps"));
        resetAll();

        s_hud = Hud::create();
        if (s_hud) this->addChild(s_hud, 1000);
        return true;
    }

    void onQuit() {
        s_hud = nullptr;
        resetAll();
        PlayLayer::onQuit();
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        resetRun();
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (s_sim) {
            // Во время перепроигрыша смерть только отмечаем
            s_died = true;
            return;
        }
        PlayLayer::destroyPlayer(player, object);
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        if (s_sim || !shouldRun() || m_isPaused || !m_player1) return;

        long step = stepOf(this);
        bool dead = m_player1->m_isDead;

        if (!dead) {
            // Время пошло назад (возврат на чекпоинт): старые снимки не годятся
            if (step < s_lastSnapshot) resetRun();
            if (step - s_lastSnapshot >= SNAPSHOT_EVERY) {
                s_lastSnapshot = step;
                s_snapshots.push_back({ step, this->createCheckpoint() });
                if (s_snapshots.size() > SNAPSHOT_KEEP) s_snapshots.pop_front();
            }
            return;
        }

        // Анализ идёт только пока игрок мёртв, чтобы не мешать игре
        if (s_jobs.empty()) return;

        Ref<CheckpointObject> live = this->createCheckpoint();
        auto started = std::chrono::steady_clock::now();
        while (!s_jobs.empty()) {
            int window = 0;
            bool done = advance(this, s_jobs.front(), window);
            if (done) {
                Job finished = std::move(s_jobs.front());
                s_jobs.pop_front();
                finish(finished, window);
            }
            double spent = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            if (spent >= BUDGET_MS) break;
        }

        s_sim = true;
        this->loadFromCheckpoint(live);
        s_sim = false;
        m_player1->m_isDead = true;
        m_player1->setVisible(false);
    }
};

class $modify(KKFrameAudio, FMODAudioEngine) {
    void loadAudioState(FMODAudioState& state) {
        // Музыку при перепроигрыше не трогаем
        if (s_sim) return;
        FMODAudioEngine::loadAudioState(state);
    }
};

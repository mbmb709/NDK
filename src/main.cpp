#include <Geode/Geode.hpp>
#include <Geode/modify/LevelBrowserLayer.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <hiimjustin000.demons_in_between/DemonsInBetweenAPI.hpp>
#include <algorithm>
#include <vector>

using namespace geode::prelude;

namespace {
std::vector<int> freeIDs;
bool loaded = false;
GJSearchObject* openingSearch = nullptr;

void openNext() {
    auto director = CCDirector::sharedDirector();
    auto scene = director->getRunningScene();
    if (!scene || PlayLayer::get() || LevelEditorLayer::get() ||
        scene->getChildByType<FLAlertLayer>(0) ||
        !(scene->getChildByType<MenuLayer>(0) || scene->getChildByType<CreatorLayer>(0) ||
          scene->getChildByType<LevelInfoLayer>(0) || scene->getChildByType<LevelBrowserLayer>(0) ||
          scene->getChildByType<LevelSearchLayer>(0))) return;
    if (!loaded || freeIDs.empty()) {
        Notification::create(loaded ? "No Free Demons in the current list." :
            "Waiting for Demons In Between to load its list.", NotificationIcon::Info)->show();
        return;
    }
    auto stats = GameStatsManager::sharedState();
    auto levels = GameLevelManager::sharedState();
    int cursor = Mod::get()->getSavedValue<int>("last-id");
    auto start = std::upper_bound(freeIDs.begin(), freeIDs.end(), cursor);
    size_t index = start - freeIDs.begin();
    for (size_t count = 0; count < freeIDs.size(); ++count, ++index) {
        int id = freeIDs[index % freeIDs.size()];
        auto saved = levels->getSavedLevel(id);
        if (stats->hasCompletedOnlineLevel(id) || (saved && saved->m_normalPercent.value() >= 100)) continue;
        Mod::get()->setSavedValue("last-id", id);
        auto search = GJSearchObject::create(SearchType::Search, std::to_string(id));
        openingSearch = search;
        auto next = LevelBrowserLayer::scene(search);
        openingSearch = nullptr;
        if (next) director->pushScene(next);
        return;
    }
    Notification::create("All Free Demons completed!", NotificationIcon::Success)->show();
}
}

class $modify(NextBrowser, LevelBrowserLayer) {
    struct Fields { int target = 0; };
    bool init(GJSearchObject* search) {
        if (openingSearch && search == openingSearch)
            m_fields->target = Mod::get()->getSavedValue<int>("last-id");
        return LevelBrowserLayer::init(search);
    }
    void loadLevelsFinished(CCArray* levels, char const* key, int type) {
        LevelBrowserLayer::loadLevelsFinished(levels, key, type);
        if (!m_fields->target || !levels) return;
        for (auto level : CCArrayExt<GJGameLevel*>(levels)) {
            if (level->m_levelID.value() != m_fields->target) continue;
            m_fields->target = 0;
            Loader::get()->queueInMainThread([browser = Ref<LevelBrowserLayer>(this), result = Ref<GJGameLevel>(level)] {
                auto director = CCDirector::sharedDirector();
                if (browser->getParent() == director->getRunningScene())
                    director->replaceScene(LevelInfoLayer::scene(result, false));
            });
            break;
        }
    }
};

$execute {
    DemonsInBetweenLoadedEvent().listen([](std::map<int, LadderDemon> const& demons) {
        freeIDs.clear();
        for (auto const& [id, demon] : demons)
            if (id > 0 && demon.difficulty == 1) freeIDs.push_back(id);
        loaded = true;
    }).leak();
    listenForKeybindSettingPresses("next-demon", [](Keybind const&, bool down, bool repeat, double) {
        if (down && !repeat) openNext();
    });
}

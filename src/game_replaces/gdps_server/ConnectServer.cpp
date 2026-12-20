#include <Geode/Geode.hpp>
#include <Geode/modify/LevelTools.hpp>
#include <Geode/modify/LevelSelectLayer.hpp>
#include <Geode/binding/GameLevelManager.hpp>
#include <Geode/binding/LocalLevelManager.hpp>
#include <Geode/binding/GameManager.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/BoomScrollLayer.hpp>
#ifdef GEODE_IS_IOS
#include <Geode/modify/GameLevelManager.hpp>
#include <Geode/binding/GJGroundLayer.hpp>
#include <cmath>
#endif

#include <array>
#include <string>

using namespace geode::prelude;

namespace {
struct GDPSLevelInfo {
    int id;
    char const* title;
    int stars;
    GJDifficulty difficulty;
    int demon;
    int color;
    int requiredCoins;
    int coins;
    int levelLength;
};

constexpr std::array<GDPSLevelInfo, 5> GDPSLevels = {{
    {601, "Test 1",    2, GJDifficulty::Easy,   0,  5,  0, 3, 3},
    {602, "Test 2",   3, GJDifficulty::Normal, 0,  7,  0, 3, 3},
    {603, "Test 3", 5, GJDifficulty::Hard,   0,  8,  5, 3, 3},
    {604, "Test 4",     7, GJDifficulty::Harder, 0, 10, 10, 3, 3},
    {605, "Test 5",    8, GJDifficulty::Insane, 3, 11, 12, 3, 3}
}};

    GDPSLevelInfo const* gdpsFindLevel(int id) {
        for (auto const& info : GDPSLevels) {
            if (info.id == id) return &info;
        }
        return nullptr;
    }

    void gdpsConfigureLevel(GJGameLevel* level, GDPSLevelInfo const& info, bool noString) {
        level->m_levelID = info.id;
        level->m_levelType = GJLevelType::Main;
        level->m_levelName = info.title;
        level->m_audioTrack = info.id;
        level->m_stars = info.stars;
        level->m_difficulty = info.difficulty;
        level->m_demon = info.demon;
        level->m_coins = info.coins;
        level->m_levelLength = info.levelLength;
        level->m_requiredCoins = info.requiredCoins;
        if (!noString && level->m_levelString.empty()) {
            level->m_levelString = LocalLevelManager::sharedState()->getMainLevelString(info.id);
        }
    }

    int gdpsPageIndex(int page) {
        constexpr int count = static_cast<int>(GDPSLevels.size());
        return (page % count + count) % count;
    }

    ccColor3B gdpsPageColor(int page) {
        return GameManager::sharedState()->colorForIdx(GDPSLevels[gdpsPageIndex(page)].color);
    }
}

class $modify(GDPSLevelTools, LevelTools) {
    static bool verifyLevelIntegrity(std::string verifyString, int levelID) {
        return true;
    }

    $override static std::string getAudioTitle(int levelID) {
        if (auto info = gdpsFindLevel(levelID)) return info->title;
        return LevelTools::getAudioTitle(levelID);
    }

    $override static std::string getAudioFileName(int levelID) {
        switch (levelID) {
            case 601: return "Faded.ogg"_spr;
            case 602: return "Nevada.ogg"_spr;
            case 603: return "Sky High.ogg"_spr;
            case 604: return "Link.ogg"_spr;
            case 605: return "Alone.ogg"_spr;
            default: return LevelTools::getAudioFileName(levelID);
        }
    }

#ifndef GEODE_IS_IOS
    $override static GJGameLevel* getLevel(int levelID, bool noString) {
        auto info = gdpsFindLevel(levelID);
        if (!info) return LevelTools::getLevel(levelID, noString);
        auto level = GJGameLevel::create();
        if (level) gdpsConfigureLevel(level, *info, noString);
        return level;
    }
#endif
};

#ifdef GEODE_IS_IOS
class $modify(GDPSMainLevelManager, GameLevelManager) {
    $override GJGameLevel* getMainLevel(int levelID, bool noString) {
        auto info = gdpsFindLevel(levelID);
        if (!info) return GameLevelManager::getMainLevel(levelID, noString);

        auto key = std::to_string(levelID);
        auto level = m_mainLevels
            ? typeinfo_cast<GJGameLevel*>(m_mainLevels->objectForKey(key))
            : nullptr;
        if (!level) {
            level = GJGameLevel::create();
            if (!level) return nullptr;
            if (m_mainLevels) m_mainLevels->setObject(level, key);
        }
        gdpsConfigureLevel(level, *info, noString);
        return level;
    }
};
#endif

class $modify(GDPSLevelSelectLayer, LevelSelectLayer) {
    bool init(int pageID) {
        if (!LevelSelectLayer::init(pageID)) return false;
        if (!m_scrollLayer || !m_scrollLayer->m_dynamicObjects || !m_scrollLayer->m_dots) {
            return true;
        }

        auto manager = GameLevelManager::get();
        if (!manager) return true;
        std::array<GJGameLevel*, GDPSLevels.size()> levels{};
        for (std::size_t i = 0; i < levels.size(); ++i) {
            levels[i] = manager->getMainLevel(GDPSLevels[i].id, true);
            if (!levels[i]) return true;
        }

        int currentPage = gdpsPageIndex(m_scrollLayer->m_page);
        m_scrollLayer->m_dynamicObjects->removeAllObjects();
        for (auto level : levels) {
            m_scrollLayer->m_dynamicObjects->addObject(level);
        }

        for (auto dot : CCArrayExt<CCSprite*>(m_scrollLayer->m_dots)) {
            dot->removeFromParent();
        }
        m_scrollLayer->m_dots->removeAllObjects();

        int levelCount = static_cast<int>(levels.size());
        auto batchNode = CCSpriteBatchNode::create("smallDot.png", levelCount);
        m_scrollLayer->addChild(batchNode, 5);
        for (int i = 0; i < levelCount; ++i) {
            auto dot = CCSprite::create("smallDot.png");
            batchNode->addChild(dot);
            m_scrollLayer->m_dots->addObject(dot);
        }

        m_scrollLayer->m_page = currentPage;
        m_scrollLayer->updateDots(0.f);
        m_scrollLayer->updatePages();
        m_scrollLayer->moveToPage(currentPage);
        m_scrollLayer->repositionPagesLooped();
#ifdef GEODE_IS_IOS
        gdpsApplyColor(gdpsPageColor(currentPage));
#endif
        return true;
    }

#ifdef GEODE_IS_IOS
    void gdpsApplyColor(ccColor3B color) {
        if (m_backgroundSprite) m_backgroundSprite->setColor(color);
        if (m_groundLayer && m_groundLayer->m_ground1Sprite) {
            m_groundLayer->updateGround01Color(color);
        }
        if (m_groundLayer && m_groundLayer->m_ground2Sprite) {
            m_groundLayer->updateGround02Color(color);
        }
    }

    void scrollLayerMoved(CCPoint position) override {
        LevelSelectLayer::scrollLayerMoved(position);
        if (!m_scrollLayer || !m_scrollLayer->m_dynamicObjects ||
            m_scrollLayer->m_dynamicObjects->count() != GDPSLevels.size()) return;

        float width = m_scrollLayer->getContentSize().width - m_scrollLayer->m_pageOffset;
        if (width <= 0.f) return;
        float page = -position.x / width;
        if (!std::isfinite(page)) return;
        int left = static_cast<int>(std::floor(page));
        float t = page - static_cast<float>(left);
        auto a = gdpsPageColor(left);
        auto b = gdpsPageColor(left + 1);
        auto blend = [t](unsigned char from, unsigned char to) {
            return static_cast<unsigned char>(from + (to - from) * t + 0.5f);
        };
        gdpsApplyColor(ccc3(blend(a.r, b.r), blend(a.g, b.g), blend(a.b, b.b)));
    }
#else
    ccColor3B colorForPage(int pageID) {
        return gdpsPageColor(pageID);
    }
#endif
};

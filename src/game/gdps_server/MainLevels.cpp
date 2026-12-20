#include <Geode/Geode.hpp>
#include <Geode/ObjectIDs.hpp>
#include <Geode/modify/LevelTools.hpp>
#include <Geode/modify/LocalLevelManager.hpp>
#include <Geode/modify/LevelSelectLayer.hpp>
#include <Geode/modify/LevelPage.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/binding/GameLevelManager.hpp>
#include <Geode/binding/GameManager.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/BoomScrollLayer.hpp>
#include <Geode/ui/Notification.hpp>
#include <Geode/cocos/support/zip_support/ZipUtils.h>
#include <Geode/utils/file.hpp>
#include <Geode/modify/GameLevelManager.hpp>
#include <Geode/binding/GJGroundLayer.hpp>
#ifndef GEODE_IS_IOS
#include <Geode/modify/GameStatsManager.hpp>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

using namespace geode::prelude;

namespace {
    constexpr std::array GDPSLevels = {601, 602, 603, 604, 605, 606};

    struct GDPSLevelInfo {
        char const* title;
        int stars;
        GJDifficulty difficulty;
        int demon;
        int coins;
        int levelLength;
        int requiredCoins;
        ccColor3B color;
    };

    constexpr GDPSLevelInfo gdpsInfo(int levelID) {
        switch (levelID) {
            case 601:
                return {
                    .title = "Test 1",
                    .stars = 2,
                    .difficulty = GJDifficulty::Easy,
                    .demon = 0,
                    .coins = 3,
                    .levelLength = 3,
                    .requiredCoins = 0,
                    .color = {0, 125, 255}
                };
            case 602:
                return {
                    .title = "Test 2",
                    .stars = 3,
                    .difficulty = GJDifficulty::Normal,
                    .demon = 0,
                    .coins = 3,
                    .levelLength = 3,
                    .requiredCoins = 0,
                    .color = {125, 0, 255}
                };
            case 603:
                return {
                    .title = "Test 3",
                    .stars = 5,
                    .difficulty = GJDifficulty::Hard,
                    .demon = 0,
                    .coins = 3,
                    .levelLength = 3,
                    .requiredCoins = 0,
                    .color = {255, 0, 255}
                };
            case 604:
                return {
                    .title = "Test 4",
                    .stars = 7,
                    .difficulty = GJDifficulty::Harder,
                    .demon = 0,
                    .coins = 3,
                    .levelLength = 3,
                    .requiredCoins = 0,
                    .color = {255, 0, 0}
                };
            case 605:
                return {
                    .title = "Test 5",
                    .stars = 8,
                    .difficulty = GJDifficulty::Insane,
                    .demon = 3,
                    .coins = 3,
                    .levelLength = 3,
                    .requiredCoins = 0,
                    .color = {255, 125, 0}
                };
            case 606:
                return {
                    .title = "Test 6",
                    .stars = 10,
                    .difficulty = GJDifficulty::Demon,
                    .demon = 3,
                    .coins = 3,
                    .levelLength = 3,
                    .requiredCoins = 12,
                    .color = {145, 20, 45}
                };
            default:
                return {};
        }
    }

    static_assert([] {
        for (int id : GDPSLevels) {
            auto info = gdpsInfo(id);
            if (!info.title || !*info.title || info.coins < 0 || info.coins > 3 ||
                std::count(GDPSLevels.begin(), GDPSLevels.end(), id) != 1) return false;
        }
        return !GDPSLevels.empty();
    }());

    std::string_view gdpsTrim(std::string_view s) {
        if (s.starts_with("\xEF\xBB\xBF")) s.remove_prefix(3);
        auto first = s.find_first_not_of(" \r\n\t");
        if (first == s.npos) return {};
        return s.substr(first, s.find_last_not_of(" \r\n\t") - first + 1);
    }

    std::string_view gdpsInnerString(std::string_view xml) {
        for (std::string_view key : {"<k>k4</k>", "<key>k4</key>"}) {
            auto pos = xml.find(key);
            if (pos == xml.npos) continue;
            auto tail = gdpsTrim(xml.substr(pos + key.size()));
            for (std::string_view tag : {"<s>", "<string>"}) {
                if (!tail.starts_with(tag)) continue;
                tail.remove_prefix(tag.size());
                auto end = tail.find(tag == "<s>" ? "</s>" : "</string>");
                if (end != tail.npos) return gdpsTrim(tail.substr(0, end));
            }
        }
        return {};
    }

    std::string gdpsDecode(std::string data) {
        for (int step = 0; step < 4; ++step) {
            auto s = gdpsTrim(data);
            if (s.empty() || s.find('\0') != s.npos) return {};
            if (s.starts_with("k") && s.find(',') < s.find(';') && s.find(';') != s.npos) {
                return std::string(s);
            }
            if (s.starts_with("<")) {
                data = std::string(gdpsInnerString(s));
                continue;
            }
            if (!s.starts_with("H4sI") && !s.starts_with("eJ") &&
                !s.starts_with("eN") && !s.starts_with("eA") && !s.starts_with("eF")) return {};
            std::string encoded(s);
            std::erase_if(encoded, [](char c) {
                return c == '\n' || c == '\r' || c == ' ' || c == '\t';
            });
            std::replace(encoded.begin(), encoded.end(), '+', '-');
            std::replace(encoded.begin(), encoded.end(), '/', '_');
            if (encoded.size() % 4 == 1) return {};
            while (encoded.size() % 4) encoded += '=';
            data = cocos2d::ZipUtils::decompressString(encoded, false, 0);
        }
        return {};
    }

    bool gdpsNextPair(std::string_view& input, std::string_view& key, std::string_view& value) {
        auto comma = input.find(',');
        if (comma == input.npos) return false;
        key = input.substr(0, comma);
        input.remove_prefix(comma + 1);
        auto end = input.find(',');
        value = input.substr(0, end);
        input.remove_prefix(end == input.npos ? input.size() : end + 1);
        return true;
    }

    int gdpsGoldCoins(std::string& raw) {
        struct Coin {
            std::size_t start;
            std::size_t length;
            int slot;
            bool gold;
        };
        std::array<Coin, 3> coins{};
        std::array<bool, 4> used{};
        auto const userID = std::to_string(ObjectID::UserCoin);
        auto const goldID = std::to_string(ObjectID::GoldCoin);
        std::string_view data(raw);
        auto header = data.find(';');
        if (header == data.npos) return -1;
        int count = 0;
        bool hasObjects = false;
        for (auto begin = header + 1; begin < data.size();) {
            auto end = data.find(';', begin);
            if (end == data.npos) end = data.size();
            auto object = data.substr(begin, end - begin);
            std::string_view key, value, id;
            int slot = 0;
            while (gdpsNextPair(object, key, value)) {
                if (key == "1") {
                    id = value;
                    if (id != userID && id != goldID) break;
                }
                if (key == "12" && value.size() == 1 && value[0] >= '1' && value[0] <= '3')
                    slot = value[0] - '0';
            }
            if (!id.empty()) hasObjects = true;
            if (id == userID || id == goldID) {
                if (count == 3) return -2;
                coins[count++] = {begin, end - begin, slot, id == goldID};
            }
            begin = end + 1;
        }
        if (!hasObjects) return -1;

        for (bool gold : {true, false}) {
            for (int i = 0; i < count; ++i) {
                auto& coin = coins[i];
                if (coin.gold != gold) continue;
                if (coin.slot && !used[coin.slot]) used[coin.slot] = true;
                else coin.slot = 0;
            }
        }
        for (int i = 0; i < count; ++i) {
            if (coins[i].slot) continue;
            for (int slot = 1; slot <= 3; ++slot) {
                if (used[slot]) continue;
                used[slot] = true;
                coins[i].slot = slot;
                break;
            }
        }
        for (int i = count - 1; i >= 0; --i) {
            auto const& coin = coins[i];
            auto object = std::string_view(raw).substr(coin.start, coin.length);
            std::string_view key, value;
            std::string result = "1," + goldID;
            while (gdpsNextPair(object, key, value)) {
                if (key == "1" || key == "12") continue;
                result += ',';
                result += key;
                result += ',';
                result += value;
            }
            result += ",12," + std::to_string(coin.slot);
            raw.replace(coin.start, coin.length, result);
        }
        return count;
    }

    struct GDPSData {
        std::string encoded;
        std::string error;
        int coins = 0;
    };

    GDPSData gdpsLoad(int id) {
        auto info = gdpsInfo(id);
        auto dir = Mod::get()->getResourcesDir();
        auto number = std::to_string(id);
        auto title = std::string(info.title);
        auto name = number + ".gdlvl";
        auto fileData = file::readString(dir / name);
        if (!fileData) {
            name = title + ".gdlvl";
            fileData = file::readString(dir / name);
        }
        if (!fileData) return {{}, fmt::format("Missing {}.gdlvl or {}.gdlvl", id, title)}; 
        auto raw = gdpsDecode(std::move(fileData).unwrap());
        auto count = gdpsGoldCoins(raw);
        if (count == -2) return {{}, name + " contains more than 3 coins."};
        if (count < 0) return {{}, name + " contains invalid or empty level data."};
        if (count != info.coins) {
            log::warn("GDPS: {} contains {} coins, expected {}. Using the file count.", name, count, info.coins);
        }
        auto encoded = cocos2d::ZipUtils::compressString(raw, false, 6, 0);
        if (encoded.empty()) return {{}, "Unable to encode " + name};
        log::info("GDPS: loaded {} for level {} with {} secret coins", name, id, count);
        return {std::move(encoded), {}, count};
    }

    GDPSData const& gdpsData(int id) {
        static std::array<GDPSData, GDPSLevels.size()> cache{};
        static std::array<std::once_flag, GDPSLevels.size()> flags{};
        static GDPSData const unknown{{}, "Unregistered level"};
        auto pos = std::find(GDPSLevels.begin(), GDPSLevels.end(), id);
        if (pos == GDPSLevels.end()) return unknown;
        auto i = static_cast<std::size_t>(pos - GDPSLevels.begin());
        std::call_once(flags[i], [i, id] {
            cache[i] = gdpsLoad(id);
            if (!cache[i].error.empty()) log::error("GDPS: {}", cache[i].error);
        });
        return cache[i];
    }

    void gdpsConfigureLevel(GJGameLevel* level, int id, bool noString) {
        auto info = gdpsInfo(id);
        level->m_levelID = id;
        level->m_levelType = GJLevelType::Main;
        level->m_levelName = info.title;
        level->m_audioTrack = id;
        level->m_stars = info.stars;
        level->m_difficulty = info.difficulty;
        level->m_demon = info.demon;
        level->m_coins = info.coins;
        level->m_levelLength = info.levelLength;
        level->m_requiredCoins = info.requiredCoins;
        if (!noString) {
            auto const& data = gdpsData(id);
            level->m_levelString = data.encoded;
            if (data.error.empty()) level->m_coins = data.coins;
        }
    }

    int gdpsReturnPage = -1;

    int gdpsPageIndex(int page) {
        constexpr int count = static_cast<int>(GDPSLevels.size()) + 1;
        return (page % count + count) % count;
    }

    ccColor3B gdpsPageColor(int page) {
        auto index = gdpsPageIndex(page);
        if (index == static_cast<int>(GDPSLevels.size())) return ccc3(28, 28, 28);
        return gdpsInfo(GDPSLevels[index]).color;
    }
}

class $modify(GDPSLocalLevels, LocalLevelManager) {
    $override std::string getMainLevelString(int id) {
        if (gdpsInfo(id).title) return gdpsData(id).encoded;
        return LocalLevelManager::getMainLevelString(id);
    }
};

class $modify(GDPSMainAudio, LevelTools) {
    $override static bool verifyLevelIntegrity(std::string data, int id) {
        if (!gdpsInfo(id).title) return LevelTools::verifyLevelIntegrity(std::move(data), id);
        auto const& saved = gdpsData(id);
        return !data.empty() && !saved.encoded.empty() &&
            data == cocos2d::ZipUtils::decompressString(saved.encoded, false, 0);
    }

    $override static std::string getAudioTitle(int id) {
        if (auto title = gdpsInfo(id).title) return title;
        return LevelTools::getAudioTitle(id);
    }

    $override static std::string getAudioFileName(int id) {
        if (auto title = gdpsInfo(id).title)
            return Mod::get()->expandSpriteName(std::string(title) + ".ogg");
        return LevelTools::getAudioFileName(id);
    }

};

class $modify(GDPSMainLevelManager, GameLevelManager) {
    $override GJGameLevel* getMainLevel(int id, bool noString) {
        if (!gdpsInfo(id).title) return GameLevelManager::getMainLevel(id, noString);
        auto key = std::to_string(id);
        auto level = m_mainLevels ? typeinfo_cast<GJGameLevel*>(m_mainLevels->objectForKey(key)) : nullptr;
        if (!level) {
            level = GJGameLevel::create();
            if (!level) return nullptr;
            if (m_mainLevels) m_mainLevels->setObject(level, key);
        }
        gdpsConfigureLevel(level, id, noString);
        return level;
    }
};
#ifndef GEODE_IS_IOS
class $modify(GDPSCoinKeys, GameStatsManager) {
    $override bool isSecretCoinValid(std::string key) {
        if (key.starts_with("unique_")) {
            for (int id : GDPSLevels) {
                auto prefix = "unique_" + std::to_string(id) + "_";
                if (key.size() == prefix.size() + 1 && key.starts_with(prefix) &&
                    key.back() >= '1' && key.back() <= '3') return true;
            }
        }
        return GameStatsManager::isSecretCoinValid(std::move(key));
    }
};
#endif

class $modify(GDPSLevelPage, LevelPage) {
    $override void onPlay(CCObject* sender) {
        if (m_level && m_level->m_levelType == GJLevelType::Main) {
            int id = m_level->m_levelID.value();
            if (id == -1) return;
            if (gdpsInfo(id).title) {
                auto const& data = gdpsData(id);
                if (!data.error.empty()) {
                    auto message = data.error.starts_with("Missing ") ? "Level not found" : "Invalid level";
                    Notification::create(message, NotificationIcon::Error, 1.5f)->show();
                    return;
                }
                m_level->m_coins = data.coins;
                m_level->m_levelString = data.encoded;
            }
        }
        LevelPage::onPlay(sender);
    }
};

class $modify(GDPSPlayedLevel, PlayLayer) {
    $override bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        gdpsReturnPage = -1;
        if (level && level->m_levelType == GJLevelType::Main) {
            auto it = std::find(GDPSLevels.begin(), GDPSLevels.end(), level->m_levelID.value());
            if (it != GDPSLevels.end()) gdpsReturnPage = static_cast<int>(it - GDPSLevels.begin());
        }
        return true;
    }
};

class $modify(GDPSMainCarousel, LevelSelectLayer) {
    bool init(int pageID) {
        int target = gdpsReturnPage;
        if (!LevelSelectLayer::init(target >= 0 ? target : pageID)) return false;
        if (!m_scrollLayer || !m_scrollLayer->m_dynamicObjects || !m_scrollLayer->m_dots) {
            return true;
        }

        auto manager = GameLevelManager::get();
        if (!manager) return true;
        std::array<GJGameLevel*, GDPSLevels.size()> levels{};
        for (std::size_t i = 0; i < levels.size(); ++i) {
            levels[i] = manager->getMainLevel(GDPSLevels[i], true);
            if (!levels[i]) return true;
        }

        auto comingSoon = GJGameLevel::create();
        if (!comingSoon) return true;
        comingSoon->m_levelID = -1;
        comingSoon->m_levelType = GJLevelType::Main;
        comingSoon->m_levelName = "Coming Soon!";
        int currentPage = target >= 0 ? target : gdpsPageIndex(m_scrollLayer->m_page);
        gdpsReturnPage = -1;
        m_scrollLayer->m_dynamicObjects->removeAllObjects();
        for (auto level : levels) {
            m_scrollLayer->m_dynamicObjects->addObject(level);
        }

        m_scrollLayer->m_dynamicObjects->addObject(comingSoon);

        for (auto dot : CCArrayExt<CCSprite*>(m_scrollLayer->m_dots)) {
            dot->removeFromParent();
        }
        m_scrollLayer->m_dots->removeAllObjects();

        int levelCount = static_cast<int>(levels.size()) + 1;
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
        m_scrollLayer->instantMoveToPage(currentPage);
        m_scrollLayer->repositionPagesLooped();
        gdpsApplyColor(gdpsPageColor(currentPage));
        return true;
    }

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
            m_scrollLayer->m_dynamicObjects->count() != GDPSLevels.size() + 1) return;

        float width = m_scrollLayer->getContentSize().width - m_scrollLayer->m_pageOffset;
        if (width <= 0.f) return;
        float page = -position.x / width;
        if (!std::isfinite(page)) return;
        int left = static_cast<int>(std::floor(page));
        float t = page - static_cast<float>(left);
        t = std::clamp((t - 0.15f) / 0.70f, 0.f, 1.f);
        t = t * t * (3.f - 2.f * t);
        auto a = gdpsPageColor(left);
        auto b = gdpsPageColor(left + 1);
        auto blend = [t](unsigned char from, unsigned char to) {
            return static_cast<unsigned char>(from + (to - from) * t + 0.5f);
        };
        gdpsApplyColor(ccc3(blend(a.r, b.r), blend(a.g, b.g), blend(a.b, b.b)));
    }
};

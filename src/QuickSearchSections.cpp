#include <Geode/Geode.hpp>
#include <Geode/modify/LevelSearchLayer.hpp>
#include <Geode/modify/LevelBrowserLayer.hpp>

#include <array>
#include <string>
#include <utility>
#include <vector>
#include <algorithm>

using namespace geode::prelude;

namespace {
    constexpr std::array<char const*, 9> kQuickSearchButtonIDs = {
        "downloads-button",
        "likes-button",
        "sent-button",
        "trending-button",
        "recent-button",
        "magic-button",
        "awarded-button",
        "followed-button",
        "friends-button"
    };

    constexpr std::array<char const*, 9> kSectionNames = {
        "Section 1", "Section 2", "Section 3",
        "Section 4", "Section 5", "Section 6",
        "Section 7", "Section 8", "Section 9"
    };

    struct SavedTextNode {
        CCNode* node = nullptr;
        bool wasVisible = true;
    };

    void collectTextNodes(CCNode* parent, std::vector<SavedTextNode>& output) {
        if (!parent) return;

        if (typeinfo_cast<CCFontSprite*>(parent) ||
            typeinfo_cast<CCLabelBMFont*>(parent) ||
            parent->getID() == "salamandra-search-label"_spr) {
            output.push_back({ parent, parent->isVisible() });
        }

        auto children = parent->getChildren();
        if (!children) return;

        for (auto child : CCArrayExt<CCNode*>(children)) {
            collectTextNodes(child, output);
        }
    }

    void setSavedTextVisibility(std::vector<SavedTextNode> const& nodes, bool visible) {
        for (auto const& saved : nodes) {
            if (saved.node) saved.node->setVisible(visible ? saved.wasVisible : false);
        }
    }
}

class $modify(GDPSQuickSearchSections, LevelSearchLayer) {
    struct Fields {
        std::array<CCMenuItemSpriteExtra*, 9> buttons{};
        std::array<SEL_MenuHandler, 9> originalSelectors{};
        std::array<int, 9> originalTags{};
        std::array<CCLabelBMFont*, 9> sectionLabels{};
        std::array<std::vector<SavedTextNode>, 9> savedText{};
        CCMenuItemSpriteExtra* nextPageButton = nullptr;
        CCMenuItemSpriteExtra* previousPageButton = nullptr;
        bool controlsReady = false;
        bool pageTwo = false;
    };

    $override
    bool init(int type) {
        if (!LevelSearchLayer::init(type)) return false;

        // Wait until the native buttons and other mods have finished decorating them.
        this->scheduleOnce(
            schedule_selector(GDPSQuickSearchSections::setupSectionPaging),
            0.08f
        );
        return true;
    }

    void setupSectionPaging(float) {
        if (m_fields->controlsReady) return;

        for (std::size_t i = 0; i < kQuickSearchButtonIDs.size(); ++i) {
            auto node = this->getChildByIDRecursive(kQuickSearchButtonIDs[i]);
            if (!node && i == 2) {
                // Some 2.2091 layouts expose this native button with its older ID.
                node = this->getChildByIDRecursive("hyped-button");
            }

            auto button = typeinfo_cast<CCMenuItemSpriteExtra*>(node);
            if (!button) {
                log::warn("GDPS Quick Search: missing native button {}", kQuickSearchButtonIDs[i]);
                return;
            }

            m_fields->buttons[i] = button;
            m_fields->originalSelectors[i] = button->m_pfnSelector;
            m_fields->originalTags[i] = button->getTag();

            auto sprite = button->getNormalImage();
            if (!sprite) return;

            collectTextNodes(sprite, m_fields->savedText[i]);

            auto label = CCLabelBMFont::create(kSectionNames[i], "bigFont.fnt");
            if (!label) return;

            label->setID("gdps-section-button-label"_spr);
            label->setAnchorPoint({ 0.5f, 0.5f });
            label->setScale(0.50f);
            label->limitLabelWidth(75.f, 3.f, 0.f);

            auto size = sprite->getContentSize();
            label->setPosition({
                size.width / 2.5f + 0.5f,
                size.height / 1.75f - 1.0f
            });
            label->setVisible(false);
            sprite->addChild(label, 20);
            m_fields->sectionLabels[i] = label;
        }

        this->createPageArrows();
        m_fields->controlsReady = true;
        this->showQuickSearchPage(false);
    }

    void createPageArrows() {
        auto firstButton = m_fields->buttons.front();
        if (!firstButton || !firstButton->getParent()) return;

        auto parent = firstButton->getParent();
        float minX = firstButton->getPositionX();
        float maxX = minX;
        float minY = firstButton->getPositionY();
        float maxY = minY;

        for (auto button : m_fields->buttons) {
            if (!button) continue;
            minX = std::min(minX, button->getPositionX());
            maxX = std::max(maxX, button->getPositionX());
            minY = std::min(minY, button->getPositionY());
            maxY = std::max(maxY, button->getPositionY());
        }

        auto leftSprite = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
        auto rightSprite = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
        if (!leftSprite || !rightSprite) {
            log::warn("GDPS Quick Search: could not load page arrow sprite");
            return;
        }
        rightSprite->setFlipX(true);

        auto left = CCMenuItemSpriteExtra::create(
            leftSprite, this, menu_selector(GDPSQuickSearchSections::onPreviousPage)
        );
        auto right = CCMenuItemSpriteExtra::create(
            rightSprite, this, menu_selector(GDPSQuickSearchSections::onNextPage)
        );
        if (!left || !right) return;

        left->setID("gdps-quick-search-previous"_spr);
        right->setID("gdps-quick-search-next"_spr);
        left->setScale(0.55f);
        right->setScale(0.55f);

        auto overlay = CCMenu::create();
        if (!overlay) return;
        overlay->setPosition(CCPointZero);
        overlay->setID("gdps-quick-search-page-controls"_spr);
        overlay->addChild(left);
        overlay->addChild(right);
        parent->addChild(overlay, 1000);

        float middleY = (minY + maxY) * 0.5f;
        left->setPosition({ minX - 24.f, middleY });
        right->setPosition({ maxX + 24.f, middleY });

        m_fields->previousPageButton = left;
        m_fields->nextPageButton = right;
    }

    void showQuickSearchPage(bool pageTwo) {
        if (!m_fields->controlsReady) return;
        m_fields->pageTwo = pageTwo;

        for (std::size_t i = 0; i < m_fields->buttons.size(); ++i) {
            auto button = m_fields->buttons[i];
            if (!button) continue;

            if (pageTwo) {
                setSavedTextVisibility(m_fields->savedText[i], false);
                if (m_fields->sectionLabels[i]) m_fields->sectionLabels[i]->setVisible(true);
                button->setTag(static_cast<int>(i + 1));
                button->m_pfnSelector = menu_selector(GDPSQuickSearchSections::onSectionSelected);
            } else {
                setSavedTextVisibility(m_fields->savedText[i], true);
                if (m_fields->sectionLabels[i]) m_fields->sectionLabels[i]->setVisible(false);
                button->setTag(m_fields->originalTags[i]);
                button->m_pfnSelector = m_fields->originalSelectors[i];
            }
        }

        if (m_fields->nextPageButton) m_fields->nextPageButton->setVisible(!pageTwo);
        if (m_fields->previousPageButton) m_fields->previousPageButton->setVisible(pageTwo);
    }

    void onNextPage(CCObject*) {
        this->showQuickSearchPage(true);
    }

    void onPreviousPage(CCObject*) {
        this->showQuickSearchPage(false);
    }

    void onSectionSelected(CCObject* sender) {
        auto item = typeinfo_cast<CCMenuItemSpriteExtra*>(sender);
        if (!item) return;

        int section = item->getTag();
        if (section < 1 || section > 9) return;

        // Custom search types 20-28 are reserved for GDPS Section 1-9.
        // The GDPS getGJLevels21.php endpoint must implement these values.
        auto search = this->getSearchObject(
            static_cast<SearchType>(19 + section),
            std::string{}
        );
        if (!search) {
            log::error("GDPS Quick Search: could not create search object for Section {}", section);
            return;
        }

        auto scene = LevelBrowserLayer::scene(search);
        if (!scene) {
            log::error("GDPS Quick Search: could not create browser scene for Section {}", section);
            return;
        }

        auto transition = CCTransitionFade::create(0.5f, scene, ccWHITE);
        if (transition) CCDirector::sharedDirector()->pushScene(transition);
        else CCDirector::sharedDirector()->pushScene(scene);
    }
};

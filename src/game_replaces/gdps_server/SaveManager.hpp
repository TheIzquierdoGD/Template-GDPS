#pragma once

#include <Geode/Geode.hpp>
#include <Geode/modify/GManager.hpp>

#include <string>

using namespace geode::prelude;

class $modify(GDPSSaveManager, GManager) {
    struct Fields {
        std::string m_originalFileName = "";
    };

    void setup() override;
};

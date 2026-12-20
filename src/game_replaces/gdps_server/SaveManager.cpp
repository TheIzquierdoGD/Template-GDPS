#include "SaveManager.hpp"
#include <asp/fs/Path.hpp>
#include <asp/fs/fs.hpp>

void GDPSSaveManager::setup() {
    if (!m_fields->m_originalFileName.empty()) {
        return GManager::setup();
    }

    asp::fs::Path dir = geode::dirs::getSaveDir() / "TGDPS";
    if (!dir.exists()) {
        auto result = asp::fs::createDirAll(dir);
        if (!result) {
            geode::log::warn(
                "Could not create GDPS save directory: {}",
                result.unwrapErr()
            );
            return GManager::setup();
        }
    }

    m_fields->m_originalFileName = m_fileName;
    m_fileName = fmt::format("TGDPS/{}", m_fields->m_originalFileName);
    GManager::setup();
}

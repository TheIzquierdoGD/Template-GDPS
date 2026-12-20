#include "SaveManager.hpp"
#include <Geode/Geode.hpp>
#include <Geode/modify/MusicDownloadManager.hpp>

using namespace geode::prelude;

class $modify(GDPSDownloads, MusicDownloadManager) {
    $override std::string pathForSongFolder(int) { return gdps::saveRoot(); }
    $override std::string pathForSFXFolder(int) { return gdps::saveRoot(); }
    $override std::string pathForNewsFolder() { return gdps::newsRoot(); }
};

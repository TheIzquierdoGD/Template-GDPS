#include "SaveManager.hpp"
#include <Geode/Geode.hpp>
#include <asp/fs/fs.hpp>
#if defined(GEODE_IS_WINDOWS)
#include <Geode/modify/CCFileUtilsWin32.hpp>
#elif defined(GEODE_IS_IOS)
#include <Geode/modify/CCFileUtilsIOS.hpp>
#elif defined(GEODE_IS_MACOS)
#include <Geode/modify/CCFileUtilsMac.hpp>
#elif defined(GEODE_IS_ANDROID)
#include <Geode/modify/CCFileUtilsAndroid.hpp>
#include <Geode/modify/FileOperation.hpp>
#endif

using namespace geode::prelude;

namespace gdps {
    static std::string createFolder(asp::fs::Path path) {
        auto result = asp::fs::createDirAll(path);
        auto name = path.string();
        if (!result) {
            log::error("GDPS: cannot create {} ({})", name, result.unwrapErr());
        }
        if (!name.empty() && name.back() != '/' && name.back() != '\\') name += '/';
        return name;
    }

    std::string const& saveRoot() {
        static auto const root = createFolder(dirs::getSaveDir() / Folder);
        return root;
    }

    std::string const& newsRoot() {
        static auto const root = createFolder(dirs::getSaveDir() / Folder / "news");
        return root;
    }
}

$on_mod(Loaded) {
    auto const& root = gdps::saveRoot();
    gdps::newsRoot();
    log::info("GDPS: save path {}", root);
}

#if defined(GEODE_IS_WINDOWS)
class $modify(GDPSWindowsFiles, CCFileUtilsWin32) {
    std::string getWritablePath() override { return gdps::saveRoot(); }
    std::string getWritablePath2() override { return gdps::saveRoot(); }
};
#else
#include <Geode/modify/CCFileUtils.hpp>
class $modify(GDPSSecondaryFiles, CCFileUtils) {
    std::string getWritablePath2() override { return gdps::saveRoot(); }
};
#if defined(GEODE_IS_IOS)
class $modify(GDPSIOSFiles, CCFileUtilsIOS) {
    std::string getWritablePath() override { return gdps::saveRoot(); }
};
#elif defined(GEODE_IS_MACOS)
class $modify(GDPSMacFiles, CCFileUtilsMac) {
    std::string getWritablePath() override { return gdps::saveRoot(); }
};
#elif defined(GEODE_IS_ANDROID)
class $modify(GDPSAndroidFiles, CCFileUtilsAndroid) {
    std::string getWritablePath() override { return gdps::saveRoot(); }
};
class $modify(GDPSAndroidSave, FileOperation) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityPre("FileOperation::getFilePath", -10000);
    }
    $override static std::string getFilePath() { return gdps::saveRoot(); }
};
#endif
#endif

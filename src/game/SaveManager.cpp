#include "SaveManager.hpp"
#include <Geode/Geode.hpp>
#include <asp/fs/fs.hpp>
#if defined(GEODE_IS_WINDOWS)
#include <Windows.h>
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

#if defined(GEODE_IS_WINDOWS)
namespace {
    std::string gdpsWritablePath(CCFileUtils*) {
        return gdps::saveRoot();
    }

    void installSaveHook(char const* name) {
        auto module = GetModuleHandleW(L"libcocos2d.dll");
        auto symbol = std::string("?") + name +
            "@CCFileUtilsWin32@cocos2d@@UEAA?AV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@XZ";
        auto address = module ? GetProcAddress(module, symbol.c_str()) : nullptr;
        if (!address) {
            log::error("GDPS: missing libcocos2d export {}", name);
            return;
        }
        auto result = Mod::get()->hook(
            reinterpret_cast<void*>(address), &gdpsWritablePath,
            std::string("CCFileUtilsWin32::") + name, tulip::hook::TulipConvention::Thiscall
        );
        if (!result) log::error("GDPS: failed to register {} ({})", name, result.unwrapErr());
        else log::info("GDPS: registered {}", name);
    }
}
#endif

$on_mod(Loaded) {
    auto const& root = gdps::saveRoot();
    gdps::newsRoot();
    log::info("GDPS: save path {}", root);
#if defined(GEODE_IS_WINDOWS)
    installSaveHook("getWritablePath");
    installSaveHook("getWritablePath2");
#endif
}

#if !defined(GEODE_IS_WINDOWS)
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

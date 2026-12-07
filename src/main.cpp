#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/binding/LocalLevelManager.hpp>
#include <Geode/binding/FLAlertLayer.hpp>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace geode::prelude;
namespace {
struct Entry { int id; const char* name; };
constexpr std::array<Entry, 23> levels{{
    {1,"Stereo Madness"},{2,"Back On Track"},{3,"Polargeist"},
    {4,"Dry Out"},{5,"Base After Base"},{6,"Cant Let Go"},
    {7,"Jumper"},{8,"Time Machine"},{9,"Cycles"},{10,"xStep"},
    {11,"Clutterfunk"},{12,"Theory of Everything"},{13,"Electroman Adventures"},
    {14,"Clubstep"},{15,"Electrodynamix"},{16,"Hexagon Force"},
    {17,"Blast Processing"},{18,"Theory of Everything 2"},
    {19,"Geometrical Dominator"},{20,"Deadlocked"},{21,"Fingerdash"},
    {22,"Dash"},{3001,"The Challenge"}
}};

struct Zip {
    struct File { std::string name; uint32_t crc, size, offset; };
    std::vector<uint8_t> data;
    std::vector<File> files;
    void u16(uint16_t n) { data.push_back(n & 255); data.push_back(n >> 8); }
    void u32(uint32_t n) { u16(n & 65535); u16(n >> 16); }
    void bytes(std::string_view s) { data.insert(data.end(), s.begin(), s.end()); }
    static uint32_t crc32(std::string_view s) {
        uint32_t c = 0xffffffffu;
        for (unsigned char b : s) {
            c ^= b;
            for (int i=0; i<8; ++i) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
        }
        return c ^ 0xffffffffu;
    }
    void add(std::string name, std::string_view content) {
        File f{std::move(name),crc32(content),static_cast<uint32_t>(content.size()),static_cast<uint32_t>(data.size())};
        u32(0x04034b50); u16(20); u16(0); u16(0); u16(0); u16(33);
        u32(f.crc); u32(f.size); u32(f.size); u16(static_cast<uint16_t>(f.name.size())); u16(0);
        bytes(f.name); bytes(content); files.push_back(std::move(f));
    }
    void finish() {
        auto start=static_cast<uint32_t>(data.size());
        for (auto const& f : files) {
            u32(0x02014b50); u16(20); u16(20); u16(0); u16(0); u16(0); u16(33);
            u32(f.crc); u32(f.size); u32(f.size); u16(static_cast<uint16_t>(f.name.size()));
            u16(0); u16(0); u16(0); u16(0); u32(0); u32(f.offset); bytes(f.name);
        }
        auto size=static_cast<uint32_t>(data.size())-start;
        u32(0x06054b50); u16(0); u16(0);
        u16(static_cast<uint16_t>(files.size())); u16(static_cast<uint16_t>(files.size()));
        u32(size); u32(start); u16(0);
    }
};
}

class $modify(ClassicExportMenu, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        auto win = CCDirector::sharedDirector()->getWinSize();
        auto menu = CCMenu::create();
        menu->setPosition({win.width - 58.f, win.height - 18.f});
        menu->setID("cosmicfox.classic-exporter/menu");
        auto label = CCLabelBMFont::create("EXPORT ZIP", "bigFont.fnt");
        if (!label) return true;
        label->setScale(0.43f);
        auto button = CCMenuItemSpriteExtra::create(label, this, menu_selector(ClassicExportMenu::onExport));
        if (!button) return true;
        menu->addChild(button);
        this->addChild(menu, 30);
        return true;
    }

    void onExport(CCObject*) {
        try {
            auto manager = LocalLevelManager::sharedState();
            if (!manager) throw std::runtime_error("LocalLevelManager unavailable");
            Zip zip;
            int count=0;
            std::string manifest="id\tname\tbytes\tfile\n";
            std::string missing;
            for (auto const& entry : levels) {
                auto raw = manager->getMainLevelString(entry.id);
                std::string level(raw.c_str(), raw.size());
                if (level.empty()) {
                    missing += std::to_string(entry.id)+" "+entry.name+"\n";
                    continue;
                }
                std::string filename = "levels/"+std::to_string(entry.id)+" - "+entry.name+".txt";
                zip.add(filename, level);
                manifest += std::to_string(entry.id)+"\t"+entry.name+"\t"+std::to_string(level.size())+"\t"+filename+"\n";
                ++count;
            }
            if (!count) throw std::runtime_error("No level strings found");
            zip.add("manifest.tsv",manifest);
            if (!missing.empty()) zip.add("missing.txt",missing);
            zip.add("README.txt","Official level strings from your local installation. For personal analysis; no music files or personal saves.\n");
            zip.finish();
            auto dir=Mod::get()->getSaveDir();
            auto path=std::filesystem::u8path(dir.string()) / "RobTop_Classic_Levels.zip";
            std::filesystem::create_directories(path.parent_path());
            std::ofstream out(path,std::ios::binary|std::ios::trunc);
            out.write(reinterpret_cast<const char*>(zip.data.data()),static_cast<std::streamsize>(zip.data.size()));
            out.close();
            if (!out) throw std::runtime_error("Cannot write ZIP");
            auto message=fmt::format("Exported {}/23 levels.\n\nFile: RobTop_Classic_Levels.zip\n\nFolder:\n{}",count,dir.string());
            if (!missing.empty()) message+="\nSee missing.txt for unavailable levels.";
            FLAlertLayer::create("Classic Exporter",message,"OK")->show();
        } catch (std::exception const& e) {
            FLAlertLayer::create("Export failed",std::string(e.what()),"OK")->show();
        }
    }
};

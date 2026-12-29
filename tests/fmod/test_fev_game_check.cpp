// What makes the client lose events. With LU_CLIENT_DIR or LU_FEV_DIR set, the check also runs
// over all projects below them, which the client plays, so it has to find nothing.

#include "fmod/fev/fev_edit.h"
#include "fmod/fev/fev_game_check.h"
#include "fmod/fev/fev_reader.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>

using namespace lu::assets;
namespace fs = std::filesystem;

namespace {

FevEvent event(const std::string& name, uint8_t guid, const std::string& category = "SFX") {
    FevEvent e = fev_new_event(name, FEV_VERSION);
    std::fill(std::begin(e.guid), std::end(e.guid), guid);
    e.category = category;
    return e;
}

FevFile project() {
    FevFile fev;
    fev.root_category.name = "master";
    fev.root_category.subcategories = {fev_new_category("SFX")};
    fev.event_groups.resize(1);
    fev.event_groups[0].name = "Top";
    fev.event_groups[0].subgroups.resize(1);
    fev.event_groups[0].subgroups[0].name = "In";
    fev.event_groups[0].subgroups[0].events = {event("a", 1)};
    fev.event_groups[0].events = {event("a", 2), event("b", 3)};
    return fev;
}

FevUserProperty property(const std::string& name, FevUserPropertyType type) {
    FevUserProperty p;
    p.name = name;
    p.type = type;
    if (type == FevUserPropertyType::STRING) p.value = std::string("Cave");
    else if (type == FevUserPropertyType::FLOAT) p.value = 1.0f;
    return p;
}

} // namespace

TEST(FevGameCheck, GuidText) {
    const uint8_t g[16] = {0xfb, 0xb5, 0x37, 0x3b, 0x4e, 0x52, 0xef, 0x4e, 0x85, 0xf8, 0x90, 0x61, 0x8b, 0x15, 0x08, 0x5b};
    EXPECT_EQ(fev_guid_text(g), "{3b37b5fb-524e-4eef-85f8-90618b15085b}");
}

TEST(FevGameCheck, Ids) {
    const auto ids = fev_event_ids(project());
    ASSERT_EQ(ids.size(), 3u);
    EXPECT_EQ(ids[0].path, "Top/In/a");
    EXPECT_EQ(ids[1].path, "Top/a");
    EXPECT_EQ(ids[2].guid[15], 3);
}

TEST(FevGameCheck, FindsEachProblem) {
    using P = FevGameProblem;
    EXPECT_TRUE(fev_game_check(project()).empty());

    auto only = [](const FevFile& fev, P::Kind kind, const std::string& path, std::span<const FevLoadedBeside> others = {}) {
        const auto found = fev_game_check(fev, others);
        EXPECT_EQ(found.size(), 1u);
        if (found.empty()) return P{};
        EXPECT_EQ(found[0].kind, kind);
        EXPECT_EQ(found[0].path, path);
        return found[0];
    };
    for (const char* none : {"master", ""}) {
        auto fev = project();
        fev.event_groups[0].events[1].category = none;
        only(fev, P::IN_MASTER, "Top/b");
    }
    auto fev = project();
    fev.event_groups[0].events[1] = event("b", 1);
    EXPECT_EQ(only(fev, P::SAME_GUID, "Top/b").other, "Top/In/a");

    fev = project();
    fev.event_groups[0].events[1] = event("a", 3);
    only(fev, P::SAME_PATH, "Top/a");

    const std::vector<FevLoadedBeside> others = {{"one.fev", {{{9}, "X/y"}}}, {"two.fev", fev_event_ids(project())}};
    fev = project();
    fev.event_groups[0].subgroups.clear();
    fev.event_groups[0].events = {event("b", 8), event("c", 3)};
    const auto p = only(fev, P::GUID_IN_FILE, "Top/c", others);
    EXPECT_EQ(p.file, "two.fev");
    EXPECT_EQ(p.other, "Top/b");
}

TEST(FevGameCheck, PropertyTypes) {
    using T = FevUserPropertyType;
    auto count = [](const char* name, T type) {
        auto fev = project();
        fev.event_groups[0].events[0].user_properties = {property(name, type)};
        return fev_game_check(fev).size();
    };
    EXPECT_EQ(count("NDAudioMixerProgram", T::STRING), 0u);
    EXPECT_EQ(count("NDAudioMixerProgram", T::FLOAT), 1u);
    EXPECT_EQ(count("NDAudioMixerProgram", T::INTEGER), 1u);
    EXPECT_EQ(count("NDAudioMixerProgramAOE", T::FLOAT), 0u);
    EXPECT_EQ(count("NDAudioMixerProgramAOE", T::INTEGER), 1u);
    EXPECT_EQ(count("NDAudioMixerProgramAOE", T::STRING), 1u);
    EXPECT_EQ(count("Other", T::INTEGER), 0u);
}

TEST(FevGameCheck, OtherLanguage) {
    EXPECT_TRUE(fev_other_language("a/VO/French/VO.fev", "a/VO/German/vo.fev"));
    EXPECT_FALSE(fev_other_language("a/VO/French/VO.fev", "a/VO/French/VO.fev"));
    EXPECT_FALSE(fev_other_language("a/VO/French/VO.fev", "b/VO/German/vo.fev"));
    EXPECT_FALSE(fev_other_language("a/x/ui.fev", "a/y/ui.fev"));
}

TEST(FevGameCheck, RealFevGameCheckFindsNothing) {
    bool any = false;
    for (const char* variable : {"LU_CLIENT_DIR", "LU_FEV_DIR"}) {
        const char* folder = std::getenv(variable);
        if (!folder) continue;
        std::vector<std::pair<fs::path, FevFile>> files;
        for (const auto& f : fs::recursive_directory_iterator(folder)) {
            if (f.path().extension() != ".fev") continue;
            std::ifstream in(f.path(), std::ios::binary);
            const std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), {});
            files.emplace_back(f.path(), fev_parse(data));
        }
        ASSERT_FALSE(files.empty()) << variable;
        any = true;
        std::vector<FevLoadedBeside> ids;
        for (const auto& [path, fev] : files) ids.push_back({path.string(), fev_event_ids(fev)});
        size_t events = 0, languages = 0;
        std::set<std::array<uint8_t, 16>> guids;
        for (size_t i = 0; i < files.size(); ++i) {
            std::vector<FevLoadedBeside> others;
            for (size_t k = 0; k < files.size(); ++k)
                if (k != i && !fev_other_language(files[i].first, files[k].first)) others.push_back(ids[k]);
            languages += files.size() - 1 - others.size() > 0;
            events += ids[i].events.size();
            for (const auto& e : ids[i].events) guids.insert(e.guid);
            for (const auto& p : fev_game_check(files[i].second, others)) ADD_FAILURE() << files[i].first << ": " << int(p.kind) << " " << p.path << " " << p.other << " " << p.file;
        }
        std::cout << "  " << variable << ": " << files.size() << " projects, " << languages << " of them in several languages, " << events << " events, "
                  << guids.size() << " GUIDs" << std::endl;
    }
    if (!any) GTEST_SKIP() << "LU_CLIENT_DIR and LU_FEV_DIR are not set";
}

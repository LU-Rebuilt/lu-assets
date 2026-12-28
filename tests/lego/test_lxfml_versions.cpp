// LXFML versions other than the game's 4.0 and 5.0, and behaviors. The files in lxfml/ are made
// by hand; tests/lxfml_validate.py checks them against the schemas.

#include <gtest/gtest.h>

#include "lego/lxfml/lxfml_reader.h"
#include "lego/lxfml/lxfml_writer.h"

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace lu::assets;

namespace {

LxfmlFile parse(const std::string& s) {
    return lxfml_parse(std::vector<uint8_t>(s.begin(), s.end()));
}

// With the given line ending, whatever git made of the file.
std::string load(const std::string& name, const std::string& line_ending = "\r\n") {
    std::ifstream f(std::string(LXFML_TEST_DIR) + "/" + name, std::ios::binary);
    EXPECT_TRUE(f) << name;
    std::string out;
    for (auto it = std::istreambuf_iterator<char>(f); it != std::istreambuf_iterator<char>(); ++it) {
        if (*it == '\r') continue;
        if (*it == '\n') out += line_ending;
        else out += *it;
    }
    return out;
}

size_t count(const std::string& text, const std::string& what) {
    size_t n = 0;
    for (size_t p = text.find(what); p != std::string::npos; p = text.find(what, p + 1)) ++n;
    return n;
}

} // namespace

TEST(LxfmlVersions, ComeBackByteForByte) {
    for (const char* name : {"v2.0.lxfml", "v5.0-behaviors.lxfml", "v5.14.lxfml", "v9.0.lxfml"}) {
        for (const char* nl : {"\r\n", "\n"}) {
            const std::string src = load(name, nl);
            const auto f = parse(src);
            EXPECT_TRUE(f.unmodeled.empty()) << name << ": " << f.unmodeled[0];
            EXPECT_EQ(lxfml_write(f), src) << name;
        }
    }
}

TEST(LxfmlVersions, Behaviors) {
    const auto f = parse(load("v5.0-behaviors.lxfml"));
    ASSERT_EQ(f.behaviors.size(), 1u);
    EXPECT_EQ(f.behaviors[0].name, "whole");
    ASSERT_EQ(f.behaviors[0].attributes.size(), 2u);
    EXPECT_EQ(f.behaviors[0].attributes[1], (std::pair<std::string, std::string>{"color", "red"}));
    const auto& brick = f.bricks.at(0);
    ASSERT_EQ(brick.behaviors.size(), 1u);
    EXPECT_EQ(brick.behaviors[0].name, "brick");
    EXPECT_EQ(brick.parts[0].behaviors.at(0).name, "part");
    EXPECT_EQ(brick.parts[0].bones[0].behaviors.at(0).name, "bone");
    EXPECT_EQ(f.group_systems.at(0).at(0).behaviors.at(0).name, "group");
}

// The game skips a wrapper anywhere but below the root, so it isn't taken for behaviors.
TEST(LxfmlVersions, BehaviorsWrapperInABrickIsListed) {
    const auto f = parse("<LXFML versionMajor=\"5\" versionMinor=\"0\"><Bricks><Brick refID=\"0\" designID=\"1\">"
                         "<Behaviors><Behavior BehaviorName=\"x\"/></Behaviors></Brick></Bricks></LXFML>");
    EXPECT_TRUE(f.bricks.at(0).behaviors.empty());
    EXPECT_EQ(f.unmodeled, std::vector<std::string>{"LXFML/Bricks/Brick/Behaviors"});
}

TEST(LxfmlVersions, FieldsOf5_14) {
    const auto f = parse(load("v5.14.lxfml"));
    ASSERT_EQ(f.bricks.size(), 3u);
    EXPECT_EQ(f.bricks[0].design_id, 3005);
    EXPECT_EQ(f.bricks[0].design_revision, "B");
    EXPECT_EQ(f.bricks[0].uuid, "00000000-0000-0000-0000-000000000001");
    EXPECT_FLOAT_EQ(f.bricks[0].parts[0].bones[0].transform[10], 0.123456789f);
    EXPECT_EQ(f.bricks[1].design_revision, "");
    EXPECT_EQ(f.bricks[1].properties.at(0).name, "CollisionDisabled");
    EXPECT_EQ(f.bricks[1].parts[0].part_type, "flex");
    EXPECT_EQ(f.bricks[1].parts[0].bones.size(), 3u);
    const auto& sticker = f.bricks[2].parts[0];
    EXPECT_EQ(sticker.sticker_sheet_id, "300;C");
    ASSERT_EQ(sticker.stickers.size(), 1u);
    EXPECT_EQ(sticker.stickers[0].stuck_to_part, "0");
    EXPECT_EQ(sticker.stickers[0].anchor, (std::array<double, 2>{0.25, -0.5}));
    const auto& joint = f.rigid_systems.at(0).joints.at(0);
    EXPECT_EQ(joint.rigid_refs.at(1).side, 1);
    EXPECT_EQ(joint.source.other.at(0).children.at(2).name, "Gear");

    ASSERT_EQ(f.instructions.size(), 1u);
    EXPECT_EQ(f.instructions[0].steps_view.camera_type, "standard");
    const auto& step = f.instructions[0].steps.at(0);
    EXPECT_EQ(step.ref_id, "0");
    EXPECT_EQ(step.view.distance, 20.5);
    EXPECT_EQ(step.view.pivot, (std::array<double, 3>{0, 0, 0}));
    EXPECT_FALSE(step.view.rotation.has_value());
    ASSERT_EQ(step.bricks.size(), 2u);
    EXPECT_EQ(step.bricks[1].brick, "2");
    EXPECT_EQ(step.properties.at(0).name, "noEOP");
    const auto& arm = step.sub_builds.at(0);
    EXPECT_EQ(arm.steps.at(0).bricks.at(0).name, "100 - BABY'S TUBE");
    EXPECT_EQ(arm.fitting_ranges.at(0), (LxfmlFittingRange{0, 0}));
    const auto& move = step.explodes.at(0);
    EXPECT_EQ(move.parts, (std::vector<std::string>{"1", "2"}));
    EXPECT_EQ(move.explosion_position, (std::array<double, 3>{0, 2, 0}));
    EXPECT_EQ(move.arrows.at(0).head_offset, -0.18);
}

TEST(LxfmlVersions, FieldsOf9_0) {
    const auto f = parse(load("v9.0.lxfml"));
    EXPECT_EQ(f.version_major, 9);
    EXPECT_EQ(f.bricks.at(1).parts[0].bones[0].uuid, "00000000-0000-0000-0000-000000000006");
    EXPECT_EQ(f.rigid_systems.at(0).rigids.at(0).bone_uuids.size(), 2u);
    ASSERT_EQ(f.bags.size(), 2u);
    EXPECT_EQ(f.bags[0].kind, "NumberedBag");
    EXPECT_EQ(f.bags[0].bricks.size(), 2u);
    EXPECT_EQ(f.bags[1].name, "Loose bricks");
    const auto& steps = f.instructions.at(0).steps;
    ASSERT_EQ(steps.size(), 2u);
    EXPECT_EQ(steps[1].view.origin, "none");
    EXPECT_EQ(steps[1].views.at(0).kind, "ExtraView");
    EXPECT_EQ(steps[1].views[0].source.other.at(1).name, "Removed");
    EXPECT_EQ(steps[1].explodes.at(0).parts.at(0), "00000000-0000-0000-0000-000000000005");
    EXPECT_EQ(f.source.other.back().name, "BIGraph");
    EXPECT_EQ(*f.source.attr("versionPatch"), "0");
}

// A changed field is written with its new value; everything else keeps its spelling and place.
TEST(LxfmlVersions, ChangedFields) {
    const std::string src = load("v5.14.lxfml");
    auto f = parse(src);
    f.bricks[0].parts[0].bones[0].transform[9] = 0.1f;
    f.bricks[1].parts[0].decoration.clear();
    f.bricks[2].design_revision = "D";
    auto& step = f.instructions[0].steps[0];
    step.view.distance = 21;
    step.view.rotation = {0, 90, 0};
    step.bricks.push_back({"new", "1", {}});
    f.bricks[0].properties.push_back({"CollisionDisabled", {}, "", true, {}});
    const std::string out = lxfml_write(f);
    EXPECT_NE(out.find("transformation=\"1,0,0,0,1,0,0,0,1,0.10000000149012,0.12345679"), std::string::npos);
    EXPECT_EQ(count(out, "decoration="), 0u);
    EXPECT_NE(out.find("<Brick refID=\"2\" designID=\"200;D\" itemNos=\"200\""), std::string::npos);
    EXPECT_NE(out.find("cameraDistance=\"21\" visibleFitting=\"-1,0,1,5,1,-1\" pivot=\"0,0,0\" rotation=\"0,90,0\">"),
              std::string::npos);
    // After the last <In> of the step, before <Explode>.
    const size_t added = out.find("<In name=\"new\" brickRef=\"1\"/>");
    ASSERT_NE(added, std::string::npos);
    EXPECT_GT(added, out.find("200 - STICKER"));
    EXPECT_LT(added, out.find("<Explode "));
    // The schema wants it before the parts.
    EXPECT_EQ(count(out, "<CollisionDisabled/>"), 2u);
    EXPECT_LT(out.find("<CollisionDisabled/>"), out.find("<Part "));

    const auto again = parse(out);
    EXPECT_EQ(again.instructions[0].steps[0].bricks.size(), 3u);
    EXPECT_EQ(lxfml_write(again), out);
}

TEST(LxfmlVersions, RemovedChildren) {
    auto f = parse(load("v9.0.lxfml"));
    f.bricks.pop_back();
    f.bags[0].bricks.pop_back();
    f.instructions[0].steps.pop_back();
    f.source.other.clear();
    const auto again = parse(lxfml_write(f));
    EXPECT_EQ(again.bricks.size(), 1u);
    EXPECT_EQ(again.bags.at(0).bricks.size(), 1u);
    EXPECT_EQ(again.instructions.at(0).steps.size(), 1u);
    EXPECT_TRUE(again.source.other.empty());
}

// Spellings that some files have.
TEST(LxfmlVersions, OtherSpellings) {
    for (const std::string src : {
             // no line ending at the end, more digits than usual, no digit before the point, "3024;"
             std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\" ?>\r\n"
                         "<LXFML versionMajor=\"5\" versionMinor=\"7\">\r\n  <Meta>\r\n"
                         "    <Application name=\"x\" versionMajor=\"2.2.3\" versionMinor=\"36 \"/>\r\n  </Meta>\r\n"
                         "  <Bricks>\r\n    <Brick refID=\"0\" designID=\"3024;\" itemNos=\"\">\r\n"
                         "      <Part refID=\"0\" designID=\"{ID}\" materials=\"1:0\">\r\n"
                         "        <Bone refID=\"0\" transformation=\"0.9999999999999999,0,0,0,1,0,0,0,1,.5,45.,0\"/>\r\n"
                         "      </Part>\r\n    </Brick>\r\n  </Bricks>\r\n</LXFML>"),
             // byte-order mark, another declaration, " />", a comment, an element that is empty but not self-closed
             std::string("\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n"
                         "<LXFML versionMajor=\"5\" versionMinor=\"2\" name=\"a&apos;b\">\r\n  <!-- note -->\r\n"
                         "  <Bricks cameraRef=\"1\" />\r\n  <BuildingInstruction name=\"x\">\r\n"
                         "    <Steps>\r\n      <Step name=\"\" pageNumber=\"\">\r\n        <MultiBuild name=\"m\">\r\n"
                         "        </MultiBuild>\r\n      </Step>\r\n    </Steps>\r\n  </BuildingInstruction>\r\n</LXFML>\r\n"),
         }) {
        const auto f = parse(src);
        EXPECT_TRUE(f.unmodeled.empty());
        EXPECT_EQ(lxfml_write(f), src);
    }
}

// A model of a late version made without a file.
TEST(LxfmlVersions, MadeFromFields) {
    LxfmlFile f;
    f.version_major = 9;
    f.format = LxfmlFormat::Bricks;
    f.has_meta = true;
    f.meta.application = {"Hand", 1, 0, {}};
    LxfmlBone bone;
    bone.uuid = "00000000-0000-0000-0000-000000000003";
    LxfmlPart part;
    part.uuid = "00000000-0000-0000-0000-000000000002";
    part.design_id = 3005;
    part.design_revision = "B";
    part.part_type = "rigid";
    part.materials = "21:0";
    part.bones = {bone};
    LxfmlBrick brick;
    brick.uuid = "00000000-0000-0000-0000-000000000001";
    brick.design_id = 3005;
    brick.design_revision = "B";
    brick.parts = {part};
    f.bricks = {brick};
    LxfmlBag bag;
    bag.uuid = "00000000-0000-0000-0000-000000000004";
    bag.bricks = {brick.uuid};
    f.bags = {bag};
    LxfmlBuildStep step;
    step.uuid = "00000000-0000-0000-0000-000000000005";
    step.name = "1";
    step.view.distance = 10;
    step.bricks = {{"3005", brick.uuid, {}}};
    LxfmlInstruction bi;
    bi.name = "Guide";
    bi.steps = {step};
    f.instructions = {bi};

    const std::string out = lxfml_write(f);
    EXPECT_EQ(count(out, "refID"), 0u);
    EXPECT_NE(out.find("<LXFML versionMajor=\"9\" versionMinor=\"0\" versionPatch=\"0\">"), std::string::npos);
    EXPECT_NE(out.find("<Brick designID=\"3005;B\" uuid=\"00000000-0000-0000-0000-000000000001\">"), std::string::npos);
    const auto again = parse(out);
    EXPECT_TRUE(again.unmodeled.empty());
    EXPECT_EQ(again.bricks.at(0).parts.at(0).design_revision, "B");
    EXPECT_EQ(again.bags.at(0).bricks, bag.bricks);
    EXPECT_EQ(again.instructions.at(0).steps.at(0).view.distance, 10);
    EXPECT_EQ(lxfml_write(again), out);
}

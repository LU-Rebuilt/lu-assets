// Where the parts of 2.1 and 4.0 files end up in LxfmlFile::bricks, and their colours, in absolute numbers.
#include <gtest/gtest.h>

#include "lego/lxfml/lxfml_convert.h"
#include "lego/lxfml/lxfml_corrections.h"
#include "lego/lxfml/lxfml_reader.h"

#include <array>
#include <span>
#include <string>

using namespace lu::assets;

namespace {

LxfmlFile parse(const std::string& text) { return lxfml_parse(std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size())); }

void expect_place(const LxfmlBrick& brick, const std::array<float, 12>& want) {
    ASSERT_EQ(brick.parts.size(), 1u);
    ASSERT_EQ(brick.parts[0].bones.size(), 1u);
    for (size_t i = 0; i < 12; ++i) EXPECT_NEAR(brick.parts[0].bones[0].transform[i], want[i], 1e-5f) << i;
}

LxfmlFile scene(const std::string& group, const std::string& part_children = "") {
    return parse("<LXFML versionMajor=\"4\" versionMinor=\"0\"><Scene><Model><Group refID=\"0\" " + group +
                 "><Part refID=\"0\" designID=\"3001\" materialID=\"21\" angle=\"0\" ax=\"0\" ay=\"1\" az=\"0\" tx=\"1\" ty=\"2\" tz=\"3\">" +
                 part_children + "</Part></Group></Model></Scene></LXFML>");
}

}  // namespace

TEST(LxfmlPlaces, PartInAMovedAndTurnedGroup) {
    expect_place(scene("angle=\"0\" ax=\"0\" ay=\"1\" az=\"0\" tx=\"10\" ty=\"20\" tz=\"30\"").bricks.at(0), {1, 0, 0, 0, 1, 0, 0, 0, 1, 11, 22, 33});
    // A quarter turn about Y takes +X to -Z and +Z to +X.
    const auto file = scene("angle=\"90\" ax=\"0\" ay=\"1\" az=\"0\" tx=\"10\" ty=\"20\" tz=\"30\"");
    expect_place(file.bricks.at(0), {0, 0, -1, 0, 1, 0, 1, 0, 0, 13, 22, 29});
    expect_place(lxfml_upconvert_to_v5(file).bricks.at(0), {0, 0, -1, 0, 1, 0, 1, 0, 0, 13, 22, 29});
}

TEST(LxfmlPlaces, ColoursAndDecorationsPerSurface) {
    const std::string at = "angle=\"0\" ax=\"0\" ay=\"1\" az=\"0\" tx=\"0\" ty=\"0\" tz=\"0\"";
    EXPECT_EQ(scene(at).bricks.at(0).parts[0].materials, "21");
    const auto two = scene(at, "<SubMaterial surfaceID=\"2\" materialID=\"40\"/>").bricks.at(0).parts[0];
    EXPECT_EQ(two.materials, "21,21,40");  // the part's own colour where a surface has none
    EXPECT_EQ(two.decoration, "");
    const auto picture = scene(at, "<Decoration surfaceID=\"2\" decorationID=\"55\"/>").bricks.at(0).parts[0];
    EXPECT_EQ(picture.materials, "21,21,21");
    EXPECT_EQ(picture.decoration, "0,55");
}

TEST(LxfmlPlaces, Version21TurnsAboutItsPivot) {
    const auto file = parse("<LXFML majorVersion=\"2\" minorVersion=\"1\"><Models><Model angle=\"0\" ax=\"0\" ay=\"1\" az=\"0\" modelName=\"m\" rotPivW=\"1\" rotPivX=\"0\" "
                            "rotPivY=\"0\" rotPivZ=\"0\" x=\"0\" y=\"0\" z=\"0\"><Brick angle=\"90\" ax=\"0\" ay=\"1\" az=\"0\" brickID=\"3001\" brickName=\"b\" brickRefID=\"0\" "
                            "materialID=\"21\" objectUniqueID=\"0\" rotPivW=\"1\" rotPivX=\"2\" rotPivY=\"0\" rotPivZ=\"0\" x=\"10\" y=\"20\" z=\"30\">"
                            "<SubBrick materialID=\"40\" surfaceID=\"1\"/></Brick></Model></Models></LXFML>");
    // The pivot (2, 0, 0) stays where it is: 12, 20, 30.
    expect_place(file.bricks.at(0), {0, 0, -1, 0, 1, 0, 1, 0, 0, 12, 20, 32});
    EXPECT_EQ(file.bricks[0].parts[0].materials, "21,40");
}

TEST(LxfmlPlaces, Version21GroupsHoldTheirBricks) {
    const std::string rest = " ax=\"0\" ay=\"1\" az=\"0\" objectUniqueID=\"0\" rotPivW=\"1\" rotPivY=\"0\" rotPivZ=\"0\" y=\"0\" z=\"0\" ";
    const auto file = parse("<LXFML majorVersion=\"2\" minorVersion=\"1\"><Models><Model modelName=\"m\" angle=\"0\" rotPivX=\"0\" x=\"100\"" + rest +
                            "><Group groupID=\"0\" groupName=\"g\" groupRefID=\"0\" angle=\"90\" rotPivX=\"2\" x=\"10\"" + rest +
                            "><Brick brickID=\"3001\" brickName=\"b\" brickRefID=\"0\" materialID=\"21\" angle=\"0\" rotPivX=\"0\" x=\"3\"" + rest +
                            "/></Group></Model></Models></LXFML>");
    // One past the group's pivot along X: after the quarter turn one past it along -Z. Then +10 and +100.
    expect_place(file.bricks.at(0), {0, 0, -1, 0, 1, 0, 1, 0, 0, 112, 0, -1});
}

namespace {

LxfmlBrick client_brick(const std::string& version, const std::string& set, int design, const std::string& place = "1,0,0,0,1,0,0,0,1,10,20,30") {
    LxfmlFile file;
    file.version_major = version[0] - '0';
    file.version_minor = version[2] - '0';
    file.meta.brick_set_version = set;
    LxfmlBrick brick;
    brick.design_id = design;
    brick.parts.resize(1);
    brick.parts[0].design_id = design;
    brick.parts[0].bones.resize(1);
    size_t at = 0;
    for (float& v : brick.parts[0].bones[0].transform) {
        v = std::stof(place.substr(at));
        at = place.find(',', at) + 1;
    }
    return lxfml_client_brick(file, brick);
}

}  // namespace

TEST(LxfmlCorrections, BrickSetVersion) {
    LxfmlFile file;
    EXPECT_EQ(lxfml_brick_set(file), (std::array<uint32_t, 4>{0, 0, 0, 0}));
    file.meta.brick_set_version = "38.3";
    EXPECT_EQ(lxfml_brick_set(file), (std::array<uint32_t, 4>{38, 3, 0, 0}));
    file.meta.brick_set_version = "1.2.3.4.5";
    EXPECT_EQ(lxfml_brick_set(file), (std::array<uint32_t, 4>{1, 2, 3, 4}));
}

TEST(LxfmlCorrections, NewNumbers) {
    const auto b = client_brick("5.0", "", 60700);
    EXPECT_EQ(b.design_id, 6015);
    EXPECT_EQ(b.parts[0].design_id, 6015);
    EXPECT_EQ(client_brick("5.4", "", 60700).design_id, 60700);  // the client does not read 5.4
    EXPECT_EQ(client_brick("4.0", "", 46212).design_id, 46212);  // 4.0 only with a version
    EXPECT_EQ(client_brick("4.0", "61", 46212).design_id, 2454);
    EXPECT_EQ(client_brick("4.0", "61", 60700).design_id, 60700);
}

TEST(LxfmlCorrections, MovedShapes) {
    expect_place(client_brick("5.0", "279", 30273), {1, 0, 0, 0, 1, 0, 0, 0, 1, 10, 20.96f, 30});
    expect_place(client_brick("5.0", "279.1", 30273), {1, 0, 0, 0, 1, 0, 0, 0, 1, 10, 20, 30});
    expect_place(client_brick("5.0", "", 30273), {1, 0, 0, 0, 1, 0, 0, 0, 1, 10, 20, 30});
    expect_place(client_brick("5.0", "68", 32059), {1, 0, 0, 0, 1, 0, 0, 0, 1, 10, 20, 29.6f});
    expect_place(client_brick("5.0", "68.1", 32059), {1, 0, 0, 0, 1, 0, 0, 0, 1, 10, 20, 30});
    // In the part's own space: after a quarter turn about Y its Z is the model's X.
    expect_place(client_brick("5.0", "68", 32059, "0,0,-1,0,1,0,1,0,0,10,20,30"), {0, 0, -1, 0, 1, 0, 1, 0, 0, 9.6f, 20, 30});
    // The turn takes +Y towards +Z.
    const float c = 0.9659258f, s = 0.2588190f;
    expect_place(client_brick("5.0", "228", 6131), {1, 0, 0, 0, c, s, 0, -s, c, 10, 20.367f, 30.097f});
    expect_place(client_brick("4.0", "38.2", 2460), {1, 0, 0, 0, 1, 0, 0, 0, 1, 9.2f, 20, 30});
    expect_place(client_brick("4.0", "38.10", 2460), {1, 0, 0, 0, 1, 0, 0, 0, 1, 10, 20, 30});
}

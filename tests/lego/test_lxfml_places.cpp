// Where the parts of 2.1 and 4.0 files end up in LxfmlFile::bricks, and their colours, in absolute numbers.
#include <gtest/gtest.h>

#include "lego/lxfml/lxfml_convert.h"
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

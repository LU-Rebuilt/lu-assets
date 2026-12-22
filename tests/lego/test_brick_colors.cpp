#include "lego/brick_assembly/brick_colors.h"
#include <gtest/gtest.h>

using namespace lu::assets;

TEST(BrickColors, KnownColorWhite) {
    auto c = brick_color_lookup(1); // Bright White
    EXPECT_NEAR(c.r, 1.0f, 0.1f);
    EXPECT_NEAR(c.g, 1.0f, 0.1f);
    EXPECT_NEAR(c.b, 1.0f, 0.1f);
    EXPECT_FLOAT_EQ(c.a, 1.0f);
}

TEST(BrickColors, KnownColorRed) {
    auto c = brick_color_lookup(21); // Bright Red
    EXPECT_GT(c.r, 0.5f);
    EXPECT_LT(c.g, 0.3f);
    EXPECT_LT(c.b, 0.3f);
}

TEST(BrickColors, UnknownReturnsWhite) {
    auto c = brick_color_lookup(99999);
    EXPECT_FLOAT_EQ(c.r, 1.0f);
    EXPECT_FLOAT_EQ(c.g, 1.0f);
    EXPECT_FLOAT_EQ(c.a, 1.0f);
}

TEST(BrickColors, DifferentMaterialsDifferentColors) {
    auto red = brick_color_lookup(21);   // Bright Red
    auto blue = brick_color_lookup(23);  // Bright Blue
    // Different materials should return different colors
    EXPECT_NE(red.r, blue.r);
}

TEST(BrickColors, MultipleLookupsConsistent) {
    auto c1 = brick_color_lookup(5);
    auto c2 = brick_color_lookup(5);
    EXPECT_FLOAT_EQ(c1.r, c2.r);
    EXPECT_FLOAT_EQ(c1.g, c2.g);
    EXPECT_FLOAT_EQ(c1.b, c2.b);
}

TEST(BrickColors, IsTheClientsTable) {
    const BrickMaterial* m = brick_material(151);  // sand green
    ASSERT_NE(m, nullptr);
    EXPECT_EQ(m->r, 95);
    EXPECT_EQ(m->g, 130);
    EXPECT_EQ(m->b, 101);
    EXPECT_EQ(brick_material(99999), nullptr);
    EXPECT_NEAR(brick_color_lookup(40).a, 150.0f / 255.0f, 1e-6f);  // transparent
    EXPECT_EQ(brick_material(148)->type, BrickMaterialType::Steel);
    EXPECT_EQ(brick_material(129)->type, BrickMaterialType::Glitter);
    // Every material is found: the table is sorted.
    int found = 0;
    for (int id = 0; id < 1000; ++id) found += brick_material(id) != nullptr;
    EXPECT_EQ(found, 165);
}

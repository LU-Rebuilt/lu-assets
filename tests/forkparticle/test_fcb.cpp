#include "forkparticle/fcb/fcb_reader.h"
#include "forkparticle/fcb/fcb_writer.h"

#include <gtest/gtest.h>

using namespace lu::assets;

namespace {
FcbFile one_force() {
    FcbFile f;
    f.forces.resize(1);
    f.forces[0].set_name("force0");
    f.forces[0].force.position = {1.0f, 2.0f, 3.0f};
    f.forces[0].force.strength = 5.0f;
    f.forces[0].force.radius = 12.0f;
    f.forces[0].force.type = 2.0f;
    return f;
}
} // namespace

TEST(Fcb, WriteThenParse) {
    auto bytes = fcb_write(one_force());
    ASSERT_EQ(bytes.size(), 68u);
    auto f = fcb_parse(bytes);
    ASSERT_EQ(f.forces.size(), 1u);
    EXPECT_EQ(f.forces[0].name(), "force0");
    EXPECT_EQ(f.forces[0].force.position[2], 3.0f);
    EXPECT_EQ(f.forces[0].force.radius, 12.0f);
    EXPECT_EQ(fcb_write(f), bytes);
}

// The editor saves in text mode: a 0x0A in the data gets a 0x0D in front of it.
TEST(Fcb, TextModeNewlines) {
    auto f = one_force();
    f.forces[0].name_raw[20] = 0x0A;
    f.forces[0].name_raw[21] = 0x0D;
    auto bytes = fcb_write(f);
    ASSERT_EQ(bytes.size(), 69u);
    EXPECT_EQ(bytes[4 + 20], 0x0D);
    EXPECT_EQ(bytes[4 + 21], 0x0A);
    auto back = fcb_parse(bytes);
    EXPECT_TRUE(back.text_mode);
    EXPECT_EQ(back.forces[0].name_raw, f.forces[0].name_raw);
    EXPECT_EQ(fcb_write(back), bytes);
}

TEST(Fcb, PlainBinaryFileStaysBinary) {
    auto f = one_force();
    f.forces[0].name_raw[20] = 0x0A;
    f.text_mode = false;
    auto bytes = fcb_write(f);
    ASSERT_EQ(bytes.size(), 68u);
    auto back = fcb_parse(bytes);
    EXPECT_FALSE(back.text_mode);
    EXPECT_EQ(fcb_write(back), bytes);
}

TEST(Fcb, BadSizesThrow) {
    auto bytes = fcb_write(one_force());
    bytes.pop_back();
    EXPECT_THROW(fcb_parse(bytes), FcbError);
    EXPECT_THROW(fcb_parse(std::vector<uint8_t>{1, 0}), FcbError);
    FcbForce f;
    EXPECT_THROW(f.set_name(std::string(32, 'a')), FcbError);
}

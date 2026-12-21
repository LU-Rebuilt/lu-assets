#include <gtest/gtest.h>
#include "gamebryo/settings/settings_reader.h"
#include "gamebryo/settings/settings_writer.h"

#include <cstring>
#include <string>
#include <vector>

using namespace lu::assets;

namespace {

// Writes bytes the way .NET's BinaryWriter does (the Animation Tool's writer).
struct NetWriter {
    std::vector<uint8_t> data;

    void u8(uint8_t v) { data.push_back(v); }
    void i32(int32_t v) { raw(&v, 4); }
    void i64(int64_t v) { raw(&v, 8); }
    void f64(double v) { raw(&v, 8); }
    void raw(const void* p, size_t n) {
        auto b = static_cast<const uint8_t*>(p);
        data.insert(data.end(), b, b + n);
    }
    void str(const std::string& s) {
        uint32_t n = static_cast<uint32_t>(s.size());
        while (n >= 0x80) { u8(static_cast<uint8_t>(n | 0x80)); n >>= 7; }
        u8(static_cast<uint8_t>(n));
        raw(s.data(), s.size());
    }
    void header(const std::string& version = "2.3.0", int32_t up = 1, double bg_height = 0.0,
                uint32_t idle = 0xFFFFFFFF) {
        str(version);
        i32(up);
        str("");
        f64(bg_height);
        i32(static_cast<int32_t>(idle));
        str("");
    }
    void folder(int32_t type, const std::string& name, int32_t children) {
        i32(type); str(name); i32(children);
    }
    void leaf(int32_t type, const std::string& name, uint32_t id) {
        i32(type); str(name); i32(static_cast<int32_t>(id));
    }
    void binding(uint32_t id, uint8_t sync = 0, int64_t key = 0, const std::string& k = "",
                 const std::string& m = "") {
        i32(static_cast<int32_t>(id)); u8(sync); i64(key); str(k); str(m);
    }
    void physics(double gravity_z = -9.8) {
        u8(0);
        f64(1.0); f64(0.01); f64(0.0); f64(0.0); f64(gravity_z); f64(0.3); f64(0.3); f64(1.0);
        i32(0);
        f64(1.0);
    }
};

// Shape of a typical LU file (amb_cat.settings): two sequences directly under the
// root, one folder with one sequence, one binding per sequence, no groups.
std::vector<uint8_t> typical(bool with_physics) {
    NetWriter w;
    w.header();
    w.folder(1, "Sequences", 3);
    w.leaf(3, "amb_cat_e_stretch", 0);
    w.folder(2, "Movement", 1);
    w.leaf(3, "amb_cat_m_walk", 2);
    w.leaf(3, "amb_cat_m_run", 4);
    w.folder(4, "Sequence Groups", 0);
    w.i32(3);
    w.binding(2);
    w.binding(0);
    w.binding(4);
    w.i32(0); // group bindings
    if (with_physics) w.physics();
    return w.data;
}

} // namespace

TEST(Settings, ParsesTypicalFile) {
    auto data = typical(true);
    SettingsFile s = settings_parse(data);
    EXPECT_EQ(s.version, "2.3.0");
    EXPECT_EQ(s.up_axis, 1);
    EXPECT_EQ(s.idle_sequence_id, 0xFFFFFFFFu);
    EXPECT_TRUE(s.background_filename.empty());
    EXPECT_TRUE(s.image_subfolder.empty());

    ASSERT_EQ(s.sequences.type, 1);
    EXPECT_EQ(s.sequences.text, "Sequences");
    ASSERT_EQ(s.sequences.children.size(), 3u);
    EXPECT_EQ(s.sequences.children[0].text, "amb_cat_e_stretch");
    EXPECT_EQ(s.sequences.children[0].id, 0u);
    const SettingsNode& folder = s.sequences.children[1];
    EXPECT_EQ(folder.type, 2);
    EXPECT_EQ(folder.text, "Movement");
    ASSERT_EQ(folder.children.size(), 1u);
    EXPECT_EQ(folder.children[0].id, 2u);
    EXPECT_EQ(s.sequences.children[2].id, 4u);
    EXPECT_EQ(s.sequence_groups.type, 4);
    EXPECT_TRUE(s.sequence_groups.children.empty());

    ASSERT_EQ(s.input_bindings.size(), 3u);
    EXPECT_EQ(s.input_bindings[0].sequence_id, 2u);
    EXPECT_TRUE(s.group_input_bindings.empty());

    ASSERT_TRUE(s.physics.has_value());
    EXPECT_DOUBLE_EQ(s.physics->timestep, 0.01);
    EXPECT_DOUBLE_EQ(s.physics->gravity_z, -9.8);
    EXPECT_TRUE(s.stale_tail.empty());
    EXPECT_EQ(settings_write(s), data);
}

TEST(Settings, NoPhysicsBlock) {
    auto data = typical(false);
    SettingsFile s = settings_parse(data);
    EXPECT_FALSE(s.physics.has_value());
    EXPECT_TRUE(s.stale_tail.empty());
    EXPECT_EQ(settings_write(s), data);
}

// A save shorter than the file on disk leaves the old file's end behind; too few
// bytes for a physics block means they are all stale.
TEST(Settings, ShortStaleTailIsKeptRaw) {
    auto data = typical(false);
    const uint8_t old_end[] = {0x33, 0x33, 0xd3, 0x3f, 0, 0, 0, 0, 0, 0, 0xf0, 0x3f};
    data.insert(data.end(), std::begin(old_end), std::end(old_end));
    SettingsFile s = settings_parse(data);
    EXPECT_FALSE(s.physics.has_value());
    EXPECT_EQ(s.stale_tail, std::vector<uint8_t>(std::begin(old_end), std::end(old_end)));
    EXPECT_EQ(settings_write(s), data);

    s.stale_tail.clear();
    EXPECT_EQ(settings_write(s), typical(false));
}

TEST(Settings, StaleTailAfterPhysics) {
    auto data = typical(true);
    data.push_back(0x2a);
    data.push_back(0x00);
    SettingsFile s = settings_parse(data);
    ASSERT_TRUE(s.physics.has_value());
    EXPECT_EQ(s.stale_tail, (std::vector<uint8_t>{0x2a, 0x00}));
    EXPECT_EQ(settings_write(s), data);
}

TEST(Settings, GroupNodesAndGroupBindings) {
    NetWriter w;
    w.header("2.3.0", 1, 0.0, 91);
    w.folder(1, "Sequences", 1);
    w.leaf(3, "mf_lookat", 91);
    w.folder(4, "Sequence Groups", 1);
    w.leaf(6, "Lookat_01", 0);
    w.i32(1);
    w.binding(91);
    w.i32(1);          // one group
    w.i32(0);          // group id 0
    w.i32(1);
    w.binding(91, 1, 0x41, "A", "Shift");
    auto data = w.data;
    SettingsFile s = settings_parse(data);
    EXPECT_EQ(s.idle_sequence_id, 91u);
    ASSERT_EQ(s.sequence_groups.children.size(), 1u);
    EXPECT_EQ(s.sequence_groups.children[0].type, 6);
    EXPECT_EQ(s.sequence_groups.children[0].text, "Lookat_01");
    ASSERT_EQ(s.group_input_bindings.size(), 1u);
    ASSERT_EQ(s.group_input_bindings[0].bindings.size(), 1u);
    const auto& b = s.group_input_bindings[0].bindings[0];
    EXPECT_EQ(b.sync, 1);
    EXPECT_EQ(b.key_code, 0x41);
    EXPECT_EQ(b.key_text, "A");
    EXPECT_EQ(b.modifier_text, "Shift");
    EXPECT_EQ(settings_write(s), data);
}

// Strings use .NET's 7-bit length prefix: 128+ bytes take two length bytes.
TEST(Settings, LongNameUsesTwoByteLength) {
    std::string name(200, 'x');
    NetWriter w;
    w.header();
    w.folder(1, "Sequences", 1);
    w.leaf(3, name, 7);
    w.folder(4, "Sequence Groups", 0);
    w.i32(0);
    w.i32(0);
    auto data = w.data;
    SettingsFile s = settings_parse(data);
    EXPECT_EQ(s.sequences.children[0].text, name);
    auto out = settings_write(s);
    EXPECT_EQ(out, data);
}

TEST(Settings, EditsReachTheOutput) {
    SettingsFile s = settings_parse(typical(true));
    s.sequences.children[1].children[0].id = 99;
    s.sequences.children[1].text = "Locomotion";
    s.physics->gravity_z = -20.0;
    s.input_bindings[0].key_text = "W";
    SettingsNode extra;
    extra.type = 3;
    extra.text = "amb_cat_new";
    extra.id = 5;
    s.sequences.children.push_back(extra);

    auto out = settings_write(s);
    EXPECT_NE(out, typical(true));
    SettingsFile again = settings_parse(out);
    EXPECT_EQ(again.sequences.children.size(), 4u);
    EXPECT_EQ(again.sequences.children[1].text, "Locomotion");
    EXPECT_EQ(again.sequences.children[1].children[0].id, 99u);
    EXPECT_EQ(again.sequences.children[3].text, "amb_cat_new");
    EXPECT_DOUBLE_EQ(again.physics->gravity_z, -20.0);
    EXPECT_EQ(again.input_bindings[0].key_text, "W");
}

TEST(Settings, DefaultFileWritesAndReads) {
    SettingsFile s;
    s.physics = SettingsPhysics{};
    auto out = settings_write(s);
    SettingsFile again = settings_parse(out);
    EXPECT_EQ(again.version, "2.3.0");
    ASSERT_TRUE(again.physics.has_value());
    EXPECT_DOUBLE_EQ(again.physics->gravity_z, -9.8);
    EXPECT_EQ(settings_write(again), out);
}

TEST(Settings, Version222Accepted) {
    NetWriter w;
    w.header("2.2.2");
    w.folder(1, "Sequences", 0);
    w.folder(4, "Sequence Groups", 0);
    w.i32(0);
    w.i32(0);
    EXPECT_EQ(settings_parse(w.data).version, "2.2.2");
}

TEST(Settings, OlderVersionRejected) {
    NetWriter w;
    w.header("2.2.1");
    EXPECT_THROW(settings_parse(w.data), SettingsError);
    SettingsFile s;
    s.version = "2.1";
    EXPECT_THROW(settings_write(s), SettingsError);
    s.version = "not a version";
    EXPECT_THROW(settings_write(s), SettingsError);
}

TEST(Settings, EmptyDataThrows) {
    EXPECT_THROW(settings_parse(std::vector<uint8_t>{}), SettingsError);
}

TEST(Settings, TruncatedFileThrows) {
    auto data = typical(false);
    for (size_t cut : {size_t(3), size_t(10), size_t(30), data.size() - 1}) {
        std::vector<uint8_t> part(data.begin(), data.begin() + cut);
        EXPECT_THROW(settings_parse(part), SettingsError) << "cut at " << cut;
    }
}

TEST(Settings, WrongRootTypeThrows) {
    NetWriter w;
    w.header();
    w.folder(4, "Sequence Groups", 0);
    w.folder(1, "Sequences", 0);
    w.i32(0);
    w.i32(0);
    EXPECT_THROW(settings_parse(w.data), SettingsError);
}

TEST(Settings, ChildCountBeyondFileThrows) {
    NetWriter w;
    w.header();
    w.folder(1, "Sequences", 1000000);
    EXPECT_THROW(settings_parse(w.data), SettingsError);
}

TEST(Settings, UnknownNodeTypeThrows) {
    NetWriter w;
    w.header();
    w.folder(1, "Sequences", 1);
    w.leaf(42, "bad", 0);
    w.folder(4, "Sequence Groups", 0);
    w.i32(0);
    w.i32(0);
    EXPECT_THROW(settings_parse(w.data), SettingsError);
}

TEST(Settings, WriterRejectsChildrenOnLeaf) {
    SettingsFile s;
    SettingsNode leaf;
    leaf.type = 3;
    leaf.children.push_back(SettingsNode{});
    s.sequences.children.push_back(leaf);
    EXPECT_THROW(settings_write(s), SettingsError);
}

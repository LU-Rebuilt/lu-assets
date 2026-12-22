#include "fmod/fev/fev_restore.h"

#include <gtest/gtest.h>

using namespace lu::assets;

namespace {

FevFile with_curve(std::vector<FevEffectEnvelopePoint> points) {
    FevFile f;
    f.version = 0x00400000;
    FevEvent e;
    e.name = "Curve";
    FevLayer l;
    FevEffectEnvelope env;
    env.name = "Volume";
    env.points = std::move(points);
    l.effect_envelopes.push_back(env);
    e.layers.push_back(l);
    FevEventGroup g;
    g.name = "Root";
    g.events.push_back(e);
    f.event_groups.push_back(g);
    return f;
}

std::vector<FevEffectEnvelopePoint>& points(FevFile& f) {
    return f.event_groups[0].events[0].layers[0].effect_envelopes[0].points;
}

}  // namespace

TEST(FevRestore, GivesRoundedPointsBack) {
    const auto original = with_curve({{0.0f, 0.0f}, {0.10224215f, 1.0f}});
    auto built = with_curve({{0.0f, 0.0f}, {0.102242f, 1.0f}});
    EXPECT_EQ(fev_restore_rounded_points(built, original), 1u);
    EXPECT_EQ(points(built)[1].position, 0.10224215f);
    EXPECT_EQ(fev_restore_rounded_points(built, original), 0u);
}

TEST(FevRestore, KeepsEditsAndAdditions) {
    const auto original = with_curve({{0.0f, 0.0f}, {0.10224215f, 1.0f}});
    auto moved = with_curve({{0.0f, 0.0f}, {0.1023f, 1.0f}});
    EXPECT_EQ(fev_restore_rounded_points(moved, original), 0u);
    auto raised = with_curve({{0.0f, 0.0f}, {0.102242f, 0.9f}});
    EXPECT_EQ(fev_restore_rounded_points(raised, original), 0u);
    // A new point before the rounded one does not hide it.
    auto added = with_curve({{0.0f, 0.0f}, {0.05f, 0.5f}, {0.102242f, 1.0f}});
    EXPECT_EQ(fev_restore_rounded_points(added, original), 1u);
    EXPECT_EQ(points(added)[1].position, 0.05f);
    EXPECT_EQ(points(added)[2].position, 0.10224215f);
    auto renamed = with_curve({{0.102242f, 1.0f}});
    renamed.event_groups[0].events[0].name = "Other";
    EXPECT_EQ(fev_restore_rounded_points(renamed, original), 0u);
}

TEST(FevRestore, SharedPointsOfRiffFiles) {
    const auto original = with_curve({{0.10224215f, 1.0f}});
    auto built = with_curve({{0.102242f, 1.0f}});
    built.is_riff = true;
    built.riff.eprp_points = {{0.102242f, 1.0f}};
    built.event_groups[0].events[0].layers[0].effect_envelopes[0].point_indices = {0};
    auto shared = built;
    EXPECT_EQ(fev_restore_rounded_points(built, original), 1u);
    EXPECT_EQ(built.riff.eprp_points[0].position, 0.10224215f);
    EXPECT_EQ(points(built)[0].position, 0.10224215f);
    // Another event's curve that uses the same slot, and never had more digits, keeps it.
    auto other = shared.event_groups[0].events[0];
    other.name = "Other";
    shared.event_groups[0].events.push_back(other);
    EXPECT_EQ(fev_restore_rounded_points(shared, original), 0u);
    EXPECT_EQ(shared.riff.eprp_points[0].position, 0.102242f);
}

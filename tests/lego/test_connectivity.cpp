#include "lego/brick_assembly/connectivity.h"
#include <gtest/gtest.h>
#include <stdexcept>
#include <string_view>

using namespace lu::assets;
namespace {
using F=ConnectorFamily;
using K=ConnectionKind;
auto read_sites(std::string_view xml) {
    return brick_connectors({reinterpret_cast<const uint8_t*>(xml.data()),xml.size()});
}
auto site(F family,int type) {
    BrickConnector c;
    c.family=family;
    c.type=type;
    return c;
}
void expect(const BrickConnector& a,const BrickConnector& b,K k) {
    EXPECT_EQ(connection_kind(a,b),k);
    EXPECT_EQ(connection_kind(b,a),k);
}

TEST(BrickGraph, PrimitiveAttributes) {
    auto v=read_sites(R"(<LEGOPrimitive><Connectivity>
      <Axel type="19" length="0.8" endCapped="1" angle="90" az="1"/>
      <Hinge type="43" oriented="1" tx="2"/>
      <Ball type="4"/><Fixed type="20" axes="2"/>
      <Rail type="0" length="12.8"/><Slider type="5" length="1.12"/>
      <Gear type="13" toothCount="20" radius="1"/>
      <Custom2DField type="22" width="2">29:0,16:4:64,22:1:1</Custom2DField>
    </Connectivity></LEGOPrimitive>)");
    ASSERT_EQ(v.size(),8u);
    EXPECT_TRUE(v[0].end_capped);
    EXPECT_LT(v[0].axis[0],-.99f);
    EXPECT_TRUE(v[1].oriented);
    EXPECT_EQ(v[1].position[0],2);
    EXPECT_EQ(v[2].family,F::Ball);
    EXPECT_EQ(v[3].axes,2);
    EXPECT_EQ(v[4].family,F::Rail);
    EXPECT_EQ(v[5].family,F::Slider);
    EXPECT_EQ(v[6].teeth,20);
    EXPECT_EQ(v[7].cell,16);
    EXPECT_EQ(v[7].position[0],.4f);
    EXPECT_THROW(read_sites("<P><Connectivity><Axel type='6' length='-1'/></Connectivity></P>"),std::runtime_error);
}

TEST(BrickGraph, StudOffsetsKeepDepthAndPolarity) {
    auto s=site(F::Field,23),r=site(F::Field,22);
    s.cell=2; r.cell=16;
    s.position[0]=.03f;
    expect(s,r,K::Attachment);
    s.position[1]=.021f;
    expect(s,r,K::None);
    s.position={.08f,0,0};
    expect(s,r,K::None);
    s.position={}; s.axis[1]=-1;
    expect(s,r,K::None);
    s.axis[1]=1; r.cell=22;
    expect(s,r,K::None);
}

TEST(BrickGraph, PinClipAndSlider) {
    auto hole=site(F::Axel,2),pin=site(F::Axel,19);
    hole.length=pin.length=.8f;
    pin.axis[1]=-1; pin.position[1]=1.2f;
    expect(hole,pin,K::Attachment);
    pin.position[1]=1.6f;
    expect(hole,pin,K::None);
    pin.position={.04f,.8f,0};
    expect(hole,pin,K::None);
    pin.position[0]=0; pin.type=6;
    expect(hole,pin,K::None);
    hole.type=7; hole.require_grabbing=true;
    expect(hole,pin,K::None);
    pin.grabbing=true;
    expect(hole,pin,K::Attachment);
    pin.type=8; hole.type=5; hole.require_grabbing=false;
    expect(hole,pin,K::Attachment);
    pin.type=4; hole.type=19;
    expect(hole,pin,K::None);
    pin.family=hole.family=F::Slider;
    pin.type=4; hole.type=5;
    expect(hole,pin,K::Attachment);
    pin.tangent={0,0,1};
    expect(hole,pin,K::None);
}

TEST(BrickGraph, JointAxesAndTypes) {
    auto a=site(F::Hinge,42),b=site(F::Hinge,43);
    b.axis={0,-1,0};
    expect(a,b,K::Attachment);
    a.oriented=true;
    expect(a,b,K::None);
    b.axis={0,0,1};
    expect(a,b,K::None);
    a.family=b.family=F::Ball;
    a.type=2; b.type=3;
    expect(a,b,K::Attachment);
    b.type=5;
    expect(a,b,K::None);
    b.type=3; b.position[0]=.1f;
    expect(a,b,K::None);
    a=site(F::Fixed,26); b=site(F::Fixed,27);
    a.axes=2;
    expect(a,b,K::Attachment);
    b.tangent={0,0,1};
    expect(a,b,K::None);
    b.family=F::Hinge;
    expect(a,b,K::None);
}

TEST(BrickGraph, MechanicalContactDoesNotAttachParts) {
    auto a=site(F::Rail,0),b=site(F::Rail,1);
    a.length=12.8f; b.position[2]=-6;
    expect(a,b,K::Contact);
    b.position[2]=-13;
    expect(a,b,K::None);
    auto gears=read_sites(R"(<P><Connectivity>
      <Gear type="3" toothCount="8" radius="0.4" tz="-0.585"/>
      <Gear type="3" toothCount="24" radius="1.2" ty="1.6" tz="-0.585"/>
    </Connectivity></P>)");
    a=gears.at(0); b=gears.at(1);
    expect(a,b,K::Contact);
    b.teeth=20;
    expect(a,b,K::None);
    b.teeth=24; b.position[2]+=.1f;
    expect(a,b,K::None);
}

TEST(BrickGraph, RigidPlacementAndLimits) {
    LxfmlFile file;
    auto& parts=file.bricks.emplace_back().parts;
    for(int i=0;i<3;++i) {
        auto& part=parts.emplace_back();
        part.ref_id=10+i; part.design_id=i==0?6141:6541;
        auto& bone=part.bones.emplace_back();
        bone.has_transformation=false;
        bone.ty=i==0?-.01f:i==1?.02f:2.f;
        bone.angle=90; bone.az=1; bone.ay=0;
    }
    int calls=0;
    auto lookup=[&](int design) {
        ++calls;
        auto c=site(F::Field,design==6141?23:22);
        c.cell=design==6141?2:16;
        c.position[0]=1;
        return std::vector{c};
    };
    auto graph=brick_graph(file,lookup,{3,1});
    EXPECT_EQ(calls,2);
    ASSERT_EQ(graph.parts.size(),3u);
    ASSERT_EQ(graph.edges.size(),1u);
    EXPECT_EQ(graph.sites[graph.edges[0].first].part,10);
    EXPECT_EQ(graph.sites[graph.edges[0].second].part,11);
    EXPECT_NEAR(graph.sites.front().site.position[1],.99f,.00001f);
    EXPECT_THROW(brick_graph(file,lookup,{3,0}),std::runtime_error);
    EXPECT_THROW(brick_graph(file,lookup,{2,1}),std::runtime_error);
    std::stop_source stop;
    stop.request_stop();
    EXPECT_THROW(brick_graph(file,lookup,{3,1,stop.get_token()}),std::runtime_error);
    parts.back().ref_id=10;
    EXPECT_THROW(brick_graph(file,lookup,{3,1}),std::runtime_error);
}
} // namespace

#include "lego/brick_assembly/brick_definition.h"
#include <cmath>
#include <stdexcept>
#include <string_view>

using namespace lu::assets;
namespace {
std::span<const uint8_t> bytes(std::string_view s) {
    return {reinterpret_cast<const uint8_t*>(s.data()),s.size()};
}
void require(bool test) { if (!test) throw std::runtime_error("brick definition regression"); }
}
int main() {
    auto xml=bytes(R"(<LEGOPrimitive>
        <Collision><Box sX="1" sY="2" sZ="3" angle="90" az="1" tx="5"/>
        <Sphere radius="0.5" ty="1"/></Collision>
        <Connectivity><Axel type="6" length="2" angle="90" az="1"/>
        <Custom2DField type="23" width="1">0,1</Custom2DField></Connectivity>
        <Bounding><Box sX="9"/></Bounding></LEGOPrimitive>)");
    auto shapes=brick_colliders(xml);
    require(shapes.size()==2 && shapes[0].half_extents[2]==3 && shapes[1].radius==.5f);
    LxfmlBone bone;
    bone.has_transformation=false; bone.angle=90; bone.ay=0; bone.az=2; bone.tx=1;
    auto combined=bone_transform(bone).compose(shapes[0].frame);
    auto p=combined.point({1,0,0});
    require(std::abs(p[0])<1e-5f && std::abs(p[1]-5)<1e-5f);
    auto sites=brick_connectors(xml);
    require(sites.size()==3 && sites[0].axis[0]<-.99f && sites[2].position[0]==.4f);
    auto side=brick_connectors(bytes(R"(<LEGOPrimitive><Connectivity>
        <Custom2DField type="22" width="2" tx="-0.4" ty="0.18" tz="0.4" angle="90" ax="-1">
        22:1:1,22:2:1,22:1:1,22:2:1,16:4:64,22:2:1,22:1:1,22:2:1,22:1:1</Custom2DField>
        <Custom2DField type="23" width="0">16:4:64</Custom2DField>
        </Connectivity></LEGOPrimitive>)"));
    require(side.size()==1 && side[0].type==22 && side[0].axis[2]<-.99f);
    require(std::abs(side[0].position[1]-.58f)<1e-5f && std::abs(side[0].position[2]-.4f)<1e-5f);
    for (auto invalid:{"<Box/>","<Sphere radius='-1'/>","<Capsule/>"}) {
        try {
            brick_colliders(bytes(std::string("<LEGOPrimitive><Collision>")+invalid+"</Collision></LEGOPrimitive>"));
        } catch (const std::exception&) { continue; }
        throw std::runtime_error("invalid collider accepted");
    }
}

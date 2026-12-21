#include "lego/brick_assembly/connectivity.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>

namespace lu::assets {
namespace {
using V = BrickVector;
using F = ConnectorFamily;
using K = ConnectionKind;
constexpr float tolerance = .02f;
constexpr float stud_distance = 2*tolerance;

V add(V a, V b, float scale=1) {
    for(int i=0;i<3;++i) a[i]+=scale*b[i];
    return a;
}
float dot(V a,V b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
V cross(V a,V b) {
    return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
}
bool near_point(V a,V b,float distance=tolerance) {
    auto d=add(a,b,-1);
    return dot(d,d)<distance*distance;
}
bool parallel(V a,V b) { return near_point(a,add({},b,dot(a,b)<0?-1.f:1.f)); }

bool axle_pair(int socket,int shaft) {
    // Axle holes also take Technic pins. Type 6 sites on a pin are
    // separate clip sockets, not an alternative way to attach the pin.
    switch(socket) {
    case 2: return shaft==3 || shaft==5 || shaft==17 || shaft==19;
    case 4: return shaft==5 || shaft==7;
    case 6: return shaft==7 || shaft==21;
    case 8: return shaft==3 || shaft==5 || shaft==7 || shaft==19;
    case 12: return shaft==5 || shaft==13;
    case 14: return shaft==15 || shaft==21;
    default: return false;
    }
}

bool overlap(const BrickConnector& a,const BrickConnector& b) {
    if(!parallel(a.axis,b.axis)) return false;
    float start=dot(add(b.position,a.position,-1),a.axis);
    if(!near_point(b.position,add(a.position,a.axis,start))) return false;
    float end=start+(dot(a.axis,b.axis)<0?-b.length:b.length);
    return std::min(a.length,std::max(start,end))-std::max(0.f,std::min(start,end))>tolerance;
}

// The rail frame's Y points up. The track extends along local -Z.
V track(const BrickConnector& rail) { return cross(rail.axis,rail.tangent); }

struct Interval {
    F family;
    float low,high;
    size_t index;
};
Interval bounds(const BrickConnector& c,size_t i) {
    float start=c.position[0],end=start;
    if(c.family==F::Rail) end+=track(c)[0]*c.length;
    if(c.family==F::Axel || c.family==F::Slider) end+=c.axis[0]*c.length;
    float extent=c.family==F::Gear?c.radius:0;
    return {c.family,std::min(start,end)-extent,std::max(start,end)+extent+stud_distance,i};
}
}

ConnectionKind connection_kind(const BrickConnector& a,const BrickConnector& b) {
    if(a.family!=b.family || a.type<0 || b.type<0) return K::None;
    if(a.type>b.type) return connection_kind(b,a);
    const bool paired=(a.type^1)==b.type;
    const V delta=add(b.position,a.position,-1);
    const bool aligned=parallel(a.axis,b.axis);
    const bool same=near_point(a.position,b.position);
    switch(a.family) {
    case F::Field:
        // A saved model can slide slightly across the stud grid. Do not
        // relax the seating depth or allow the field normals to flip.
        return a.type==22 && b.type==23 && a.cell>=5 && a.cell<=17 && b.cell>=0 && b.cell<=4 &&
            near_point(a.axis,b.axis) && near_point(a.position,b.position,stud_distance) &&
            std::abs(dot(delta,b.axis))<tolerance ? K::Attachment:K::None;
    case F::Axel: {
        const auto& socket=a.type%2==0?a:b;
        const auto& shaft=a.type%2==0?b:a;
        return axle_pair(socket.type,shaft.type) && (!shaft.require_grabbing || socket.grabbing) &&
            overlap(socket,shaft) ? K::Attachment:K::None;
    }
    case F::Slider:
        return paired && overlap(a,b) && near_point(a.tangent,b.tangent) ? K::Attachment:K::None;
    case F::Ball:
        return paired && same ? K::Attachment:K::None;
    case F::Hinge:
        return paired && same && aligned && (!(a.oriented || b.oriented) || near_point(a.axis,b.axis))
            ? K::Attachment:K::None;
    case F::Fixed:
        return paired && same && aligned && (std::max(a.axes,b.axes)<2 || near_point(a.tangent,b.tangent))
            ? K::Attachment:K::None;
    case F::Rail: {
        if(a.type!=0 || b.type!=1 || !near_point(a.axis,b.axis)) return K::None;
        auto direction=track(a);
        float along=dot(delta,direction);
        return along>=0 && along<=a.length && parallel(direction,track(b)) &&
            near_point(b.position,add(a.position,direction,along)) ? K::Contact:K::None;
    }
    case F::Gear:
        // Parallel external gears with matching tooth pitch. Contact
        // transmits motion but cannot hold two parts together.
        if(!aligned || a.teeth<=0 || b.teeth<=0 || a.radius<=0 || b.radius<=0 ||
           std::abs(a.radius*b.teeth-b.radius*a.teeth)>=tolerance ||
           std::abs(dot(delta,a.axis))>=tolerance) return K::None;
        return std::abs(std::sqrt(dot(delta,delta))-a.radius-b.radius)<tolerance ? K::Contact:K::None;
    }
    return K::None;
}

BrickGraph brick_graph(const LxfmlFile& file,const ConnectorLookup& lookup,ConnectionLimits limits) {
    BrickGraph graph;
    std::map<int,std::vector<BrickConnector>> designs;
    std::set<int> parts;
    std::vector<Interval> ranges;
    for(const auto& brick:file.bricks) for(const auto& part:brick.parts) {
        if(limits.cancel.stop_requested()) throw std::runtime_error("canceled");
        if(!parts.insert(part.ref_id).second || part.bones.size()!=1)
            throw std::runtime_error("expected distinct rigid parts with one bone each");
        graph.parts.push_back(part.ref_id);
        auto [it,fresh]=designs.try_emplace(part.design_id);
        if(fresh) it->second=lookup(part.design_id);
        if(it->second.size()>limits.max_sites-graph.sites.size())
            throw std::runtime_error("connector limit exceeded");
        auto t=bone_transform(part.bones.front());
        for(auto c:it->second) {
            c.position=t.point(c.position);
            c.axis=t.direction(c.axis);
            c.tangent=t.direction(c.tangent);
            auto range=bounds(c,graph.sites.size());
            if(!std::isfinite(range.low) || !std::isfinite(range.high) ||
               !std::isfinite(dot(c.position,c.position)) || !std::isfinite(dot(c.axis,c.axis)) ||
               !std::isfinite(dot(c.tangent,c.tangent))) throw std::runtime_error("invalid connector transform");
            if(c.family!=F::Field) ranges.push_back(range);
            graph.sites.push_back({part.ref_id,c});
        }
    }

    auto check=[&](size_t i,size_t j) {
        if(!limits.max_comparisons) throw std::runtime_error("connectivity work limit exceeded");
        --limits.max_comparisons;
        const auto& a=graph.sites[i];
        const auto& b=graph.sites[j];
        if(a.part==b.part) return;
        auto kind=connection_kind(a.site,b.site);
        if(kind==K::None) return;
        if(graph.edges.size()>=limits.max_sites) throw std::runtime_error("connection limit exceeded");
        graph.edges.push_back({i,j,kind});
    };

    // Large walls have thousands of studs in one plane. Index the sockets
    // in three dimensions and query only the cells within seating distance.
    using Cell=std::array<double,3>;
    auto cell=[](V p,double offset) {
        Cell result;
        for(int i=0;i<3;++i) result[i]=std::floor((p[i]+offset)/(2*stud_distance));
        return result;
    };
    std::map<Cell,std::vector<size_t>> sockets;
    for(size_t i=0;i<graph.sites.size();++i) {
        const auto& c=graph.sites[i].site;
        if(c.family==F::Field && c.type==22) sockets[cell(c.position,0)].push_back(i);
    }
    for(size_t i=0;i<graph.sites.size();++i) {
        if(limits.cancel.stop_requested()) throw std::runtime_error("canceled");
        const auto& c=graph.sites[i].site;
        if(c.family!=F::Field || c.type!=23) continue;
        auto lo=cell(c.position,-stud_distance),hi=cell(c.position,stud_distance);
        for(unsigned mask=0;mask<8;++mask) {
            Cell key=lo;
            bool duplicate=false;
            for(int axis=0;axis<3;++axis) if(mask & (1u<<axis)) {
                if(hi[axis]==lo[axis]) duplicate=true;
                key[axis]=hi[axis];
            }
            if(duplicate) continue;
            auto found=sockets.find(key);
            if(found!=sockets.end()) for(auto j:found->second) check(i,j);
        }
    }

    // Sweep extended sites once per family.
    std::sort(ranges.begin(),ranges.end(),[](auto a,auto b) {
        if(a.family!=b.family) return a.family<b.family;
        return a.low==b.low?a.index<b.index:a.low<b.low;
    });
    for(auto i=ranges.begin();i!=ranges.end();++i) {
        if(limits.cancel.stop_requested()) throw std::runtime_error("canceled");
        for(auto j=i+1;j!=ranges.end() && j->family==i->family && j->low<=i->high;++j)
            check(i->index,j->index);
    }
    return graph;
}
} // namespace lu::assets

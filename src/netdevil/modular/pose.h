#pragma once
#include "netdevil/modular/modular.h"
#include <cmath>
#include <stdexcept>

namespace lu::modular {
struct Pose {
    static void require(bool ok,const char* msg) { if(!ok) throw std::runtime_error(msg); }

    std::array<Point,3> basis{{{1,0,0},{0,1,0},{0,0,1}}};
    Point origin{};
    float scale = 1;
    Point rotate(Point v) const {
        Point p{};
        for (int i=0; i<3; ++i)
            for (int j=0; j<3; ++j) p[i] += basis[j][i]*v[j];
        return p;
    }
    Point point(lu::assets::Vec3 v) const {
        Point p = rotate({v.x,v.y,v.z});
        for (int i=0; i<3; ++i) {
            p[i] = origin[i] + scale*p[i];
            require(std::isfinite(p[i]), "NIF: invalid transformed vertex");
        }
        return p;
    }
    Pose child(const lu::assets::NifNode& n, bool placement) const {
        Pose result = *this;
        result.scale *= n.scale;
        require(std::isfinite(result.scale) && result.scale != 0, "NIF: invalid scale");
        if (placement) return result; // the object's own placement replaces it, all but the scale
        result.origin = point(n.translation);
        auto [x,y,z,w] = n.rotation;
        const float len = std::sqrt(x*x+y*y+z*z+w*w);
        require(std::isfinite(len) && len > 0, "NIF: invalid rotation");
        x/=len; y/=len; z/=len; w/=len;
        result.basis = {
            rotate({1-2*(y*y+z*z), 2*(x*y+w*z), 2*(x*z-w*y)}),
            rotate({2*(x*y-w*z), 1-2*(x*x+z*z), 2*(y*z+w*x)}),
            rotate({2*(x*z+w*y), 2*(y*z-w*x), 1-2*(x*x+y*y)})};
        return result;
    }
};


} // namespace lu::modular

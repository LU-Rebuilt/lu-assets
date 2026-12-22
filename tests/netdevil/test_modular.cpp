#include "netdevil/modular/modular.h"
#include "netdevil/database/fdb/fdb_view.h"

#include <iostream>
#include <stdexcept>

int main(int argc,char** argv) try {
    using lu::modular::parse_lots;
    auto rocket=parse_lots("1:4713+1:4714+1:4715");
    if(rocket!=std::vector<int32_t>{4713,4714,4715} ||
       rocket!=parse_lots("0:1:4713+1:4714+1:4715") ||
       rocket!=parse_lots("4713;4714,1:4715") ||
       parse_lots("1:1+1:2+1:3+1:4+1:5+1:6+1:7").size()!=7)
        throw std::runtime_error("LDF parsing");
    for(auto bad:{"", "1:1+1:2","1:1+1:1+1:2","1:2+1:3+1:0","1:2+1:3+1:4+",
                  "1:4+1:3+1:2147483648","1:1+0:2+1:3","1:-1+1:2+1:3"}) {
        try { parse_lots(bad); }
        catch(const std::runtime_error&) { continue; }
        throw std::runtime_error("accepted invalid LOTs");
    }
    bool rejected=false;
    try { lu::assets::FdbView({}).visit("ModuleComponent",[](auto){}); }
    catch(const lu::assets::FdbError&) { rejected=true; }
    if(!rejected) throw std::runtime_error("accepted truncated FDB");
    if(argc==2) {
        auto result=lu::modular::assemble(argv[1],"1:4714+1:4713+1:4715");
        if(result.build_type!=3 || result.parts.size()!=3 || result.parts[0].lot!=4715 ||
           result.parts[1].lot!=4714 || result.parts[2].lot!=4713 ||
           result.parts[1].offset==result.parts[2].offset)
            throw std::runtime_error("classic rocket assembly");
    }
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}

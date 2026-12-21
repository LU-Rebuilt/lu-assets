#pragma once
#include "netdevil/database/fdb/fdb_types.h"
#include <algorithm>
#include <cstring>
#include <string_view>

namespace lu::assets {

// Borrow the source buffer. Walk just the requested table without hydrating
// unrelated strings, rows or tables, or requiring SQLite at runtime.
class FdbView {
    std::span<const uint8_t> data;
    uint32_t word(size_t pos) const {
        if(pos > data.size() || data.size()-pos < 4) throw FdbError("FDB: truncated word");
        uint32_t value;
        std::memcpy(&value,data.data()+pos,4);
        return value;
    }
    std::string_view string_at(size_t pos) const {
        const auto start=word(pos);
        if(start>=data.size()) throw FdbError("FDB: invalid string offset");
        const auto* p=reinterpret_cast<const char*>(data.data()+start);
        const auto* end=static_cast<const char*>(std::memchr(p,0,data.size()-start));
        if(!end) throw FdbError("FDB: unterminated string");
        return {p,static_cast<size_t>(end-p)};
    }
public:
    explicit FdbView(std::span<const uint8_t> bytes): data(bytes) {}
    struct Row {
        const FdbView& view;
        size_t values;
        std::span<const std::string_view> names;
        size_t field(std::string_view name) const {
            auto it=std::find(names.begin(),names.end(),name);
            if(it==names.end()) throw FdbError("FDB: missing column "+std::string(name));
            return values+8*(it-names.begin());
        }
        int32_t integer(std::string_view name) const {
            auto pos=field(name);
            if(view.word(pos)!=1) throw FdbError("FDB: expected integer "+std::string(name));
            return static_cast<int32_t>(view.word(pos+4));
        }
        std::string_view text(std::string_view name) const {
            auto pos=field(name);
            auto type=view.word(pos);
            if(type==0) return {};
            if(type!=4 && type!=8) throw FdbError("FDB: expected text "+std::string(name));
            return view.string_at(pos+4);
        }
    };
    template<class Fn> void visit(std::string_view table,Fn fn) const {
        const size_t headers=word(4);
        for(size_t i=0;i<word(0);++i) {
            const size_t schema=word(headers+8*i);
            if(string_at(schema+4)!=table) continue;
            const size_t columns=word(schema+8);
            std::vector<std::string_view> names;
            for(size_t j=0;j<word(schema);++j) names.push_back(string_at(columns+8*j+4));
            const size_t rows=word(headers+8*i+4), buckets=word(rows+4);
            size_t remaining=data.size()/8;
            for(size_t j=0;j<word(rows);++j) {
                for(size_t link=word(buckets+4*j);link!=UINT32_MAX;link=word(link+4)) {
                    if(!remaining--) throw FdbError("FDB: excessive row chain");
                    const size_t row=word(link);
                    if(word(row)!=names.size()) throw FdbError("FDB: row width mismatch");
                    fn(Row{*this,word(row+4),names});
                }
            }
            return;
        }
        throw FdbError("FDB: missing table "+std::string(table));
    }
};

} // namespace lu::assets

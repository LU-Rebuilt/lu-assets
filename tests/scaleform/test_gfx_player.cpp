// Runs small movies made here. Their code is put together with Code below.
#include <gtest/gtest.h>
#include "scaleform/gfx/gfx_player.h"

#include <functional>

using namespace lu::assets;

namespace {

struct Code {
    std::vector<uint8_t> d;
    Code& op(uint8_t code) { d.push_back(code); return *this; }
    Code& op(uint8_t code, const std::vector<uint8_t>& body) {
        d.push_back(code);
        d.push_back(static_cast<uint8_t>(body.size()));
        d.push_back(static_cast<uint8_t>(body.size() >> 8));
        d.insert(d.end(), body.begin(), body.end());
        return *this;
    }
    Code& push(const std::string& s) {
        std::vector<uint8_t> b{0};
        b.insert(b.end(), s.begin(), s.end());
        b.push_back(0);
        return op(0x96, b);
    }
    Code& push(int v) { return op(0x96, {7, static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 24)}); }
    Code& reg(int r) { return op(0x96, {4, static_cast<uint8_t>(r)}); }
    Code& var(const std::string& name) { return push(name).op(0x1C); }
    Code& get(const std::string& name) { return push(name).op(0x4E); }
    Code& jump(uint8_t code, int by) { return op(code, {static_cast<uint8_t>(by), static_cast<uint8_t>(by >> 8)}); }
    // function (a, b, ...) in plain variables, left on the stack
    Code& function(const std::vector<std::string>& parameters, const Code& body) {
        std::vector<uint8_t> b{0, static_cast<uint8_t>(parameters.size()), 0};
        for (const auto& p : parameters) { b.insert(b.end(), p.begin(), p.end()); b.push_back(0); }
        b.push_back(static_cast<uint8_t>(body.d.size()));
        b.push_back(static_cast<uint8_t>(body.d.size() >> 8));
        op(0x9B, b);
        d.insert(d.end(), body.d.begin(), body.d.end());
        return *this;
    }
    // name = what `value` leaves
    Code& let(const std::string& name, const std::function<void(Code&)>& value) { push(name); value(*this); return op(0x1D); }
};

GfxTag tag(uint16_t type, std::vector<uint8_t> data = {}) { GfxTag t; t.type = type; t.data = std::move(data); return t; }
GfxTag place(uint16_t depth, uint16_t id, const std::string& name) {
    std::vector<uint8_t> d{0x22, static_cast<uint8_t>(depth), 0, static_cast<uint8_t>(id), 0};
    d.insert(d.end(), name.begin(), name.end());
    d.push_back(0);
    return tag(26, d);
}
GfxTag sprite(uint16_t id, int frames, const std::vector<std::pair<int, Code>>& scripts) {
    std::vector<uint8_t> d{static_cast<uint8_t>(id), 0, static_cast<uint8_t>(frames), 0};
    auto add = [&](uint16_t type, const std::vector<uint8_t>& body) {
        const uint32_t head = type * 64u | 63u;
        const uint32_t n = static_cast<uint32_t>(body.size());
        for (uint32_t b : {head & 0xFF, head >> 8, n & 0xFF, n >> 8 & 0xFF, n >> 16 & 0xFF, n >> 24}) d.push_back(static_cast<uint8_t>(b));
        d.insert(d.end(), body.begin(), body.end());
    };
    for (int f = 0; f < frames; ++f) {
        for (const auto& [at, code] : scripts) if (at == f) { auto c = code.d; c.push_back(0); add(12, c); }
        add(1, {});
    }
    d.push_back(0);
    d.push_back(0);
    return tag(39, d);
}
GfxTag script(Code c) { c.d.push_back(0); return tag(12, c.d); }
GfxTag text_field(uint16_t id, const std::string& text) {  // 100 x 20 pixels, black, not to be edited
    std::vector<uint8_t> d{static_cast<uint8_t>(id), 0, 0x60, 0x00, 0x3E, 0x80, 0x00, 0x0C, 0x80, 0x88, 0x00, 0};
    d.insert(d.end(), text.begin(), text.end());
    d.push_back(0);
    return tag(37, d);
}
GfxFile movie(std::vector<GfxTag> tags, int frames = 1) {
    GfxFile f;
    f.swf_version = 8;
    f.frame_rate = 30 * 256;
    f.frame_count = static_cast<uint16_t>(frames);
    f.tags = std::move(tags);
    f.tags.push_back(tag(0));
    return f;
}

struct Played {
    std::vector<std::string> asked;
    GfxPlayer player{[this] { GfxHost h; h.call = [this](const std::string& name, const std::vector<GfxValue>& a) { asked.push_back(name + (a.empty() ? "" : ":" + a[0].text)); return GfxValue(std::string("answer")); }; return h; }()};
    explicit Played(const GfxFile& f) { EXPECT_TRUE(player.open("test.gfx", f)); }
    std::string at(const std::string& path) { return player.text_of(player.get(path)); }
};

} // namespace

TEST(GfxPlayer, CountsJoinsAndCompares) {
    Code c;
    c.let("sum", [](Code& c) { c.push(2).push(3).op(0x47); });
    c.let("joined", [](Code& c) { c.push("a").push(3).op(0x47); });
    c.let("product", [](Code& c) { c.push(7).push(3).op(0x0C); });
    c.let("less", [](Code& c) { c.push(2).push(10).op(0x48); });
    c.let("less_as_text", [](Code& c) { c.push("2").push("10").op(0x48); });
    c.let("same", [](Code& c) { c.push(2).push("2").op(0x49); });
    c.let("strictly", [](Code& c) { c.push(2).push("2").op(0x66); });
    c.let("half", [](Code& c) { c.push(1).push(2).op(0x0D); });
    c.let("nothing", [](Code& c) { c.var("not_there"); });
    c.let("nan", [](Code& c) { c.push("x").op(0x4A); });
    c.let("nan_is_nan", [](Code& c) { c.var("nan").var("nan").op(0x49); });
    c.let("nan_is_undefined", [](Code& c) { c.var("nan").var("not_there").op(0x49); });
    Played p(movie({script(c), tag(1)}));
    EXPECT_EQ(p.at("sum"), "5");
    EXPECT_EQ(p.at("joined"), "a3");
    EXPECT_EQ(p.at("product"), "21");
    EXPECT_EQ(p.at("less"), "true");
    EXPECT_EQ(p.at("less_as_text"), "false");
    EXPECT_EQ(p.at("same"), "true");
    EXPECT_EQ(p.at("strictly"), "false");
    EXPECT_EQ(p.at("half"), "0.5");
    EXPECT_EQ(p.at("nothing"), "undefined");
    EXPECT_EQ(p.at("nan_is_nan"), "true");
    EXPECT_EQ(p.at("nan_is_undefined"), "false");
    EXPECT_TRUE(p.player.log().empty());
}

TEST(GfxPlayer, FunctionsKeepWhatIsAroundThemAndClassesInherit) {
    Code c;
    // outer = function (n) { return function () { return n + 1; }; }; seven = outer(6)();
    c.let("outer", [](Code& c) { c.function({"n"}, Code().function({}, Code().var("n").push(1).op(0x47).op(0x3E)).op(0x3E)); });
    c.push("seven").push(0).push(6).push(1).push("outer").op(0x3D).op(0x96, {3}).op(0x52).op(0x1D);
    // Base = function (v) { this.v = v; }; Base.prototype.twice = function () { return this.v * 2; };
    c.let("Base", [](Code& c) { c.function({"v"}, Code().var("this").push("v").var("v").op(0x4F)); });
    c.var("Base").get("prototype").push("twice").function({}, Code().var("this").get("v").push(2).op(0x0C).op(0x3E)).op(0x4F);
    // Derived = function (v) { super(v + 1); }; Derived extends Base; twice() { return super.twice() + 100; }
    c.let("Derived", [](Code& c) { c.function({"v"}, Code().var("v").push(1).op(0x47).push(1).push("super").op(0x3D).op(0x17)); });
    c.var("Derived").var("Base").op(0x69);
    c.var("Derived").get("prototype").push("twice").function({}, Code().push(0).var("super").push("twice").op(0x52).push(100).op(0x47).op(0x3E)).op(0x4F);
    c.let("it", [](Code& c) { c.push(4).push(1).push("Derived").op(0x40); });
    c.let("result", [](Code& c) { c.push(0).var("it").push("twice").op(0x52); });
    c.let("is_base", [](Code& c) { c.var("it").var("Base").op(0x54); });
    c.let("Third", [](Code& c) { c.function({}, Code()); });
    Played p(movie({script(c), tag(1)}));
    EXPECT_EQ(p.at("seven"), "7");
    EXPECT_EQ(p.at("it.v"), "5");
    EXPECT_EQ(p.at("result"), "110");
    EXPECT_EQ(p.at("is_base"), "true");
    EXPECT_EQ(p.player.text_of(p.player.call("it.twice")), "110");
    // Through Function.call a method two classes up still finds the super of its own class
    p.player.run_line("Third.prototype.__proto__ = Derived.prototype");
    p.player.run_line("it.__proto__ = Third.prototype");
    EXPECT_EQ(p.player.text_of(p.player.run_line("it.twice.call(it)")), "110");
}

TEST(GfxPlayer, TimelinesPlayStopAndJump) {
    // A clip of 3 frames that stops at its last; the movie has 2 and goes round
    const GfxFile f = movie({sprite(5, 3, {{0, Code().let("seen", [](Code& c) { c.push("first"); })}, {2, Code().op(0x07)}}), place(1, 5, "clip"), tag(1), tag(1)}, 2);
    Played p(f);
    EXPECT_EQ(p.at("clip.seen"), "first");
    EXPECT_EQ(p.at("clip._currentframe"), "1");
    p.player.advance();
    EXPECT_EQ(p.at("clip._currentframe"), "2");
    EXPECT_EQ(p.at("_root._currentframe"), "2");
    p.player.advance();
    p.player.advance();
    EXPECT_EQ(p.at("clip._currentframe"), "3");
    EXPECT_EQ(p.at("_root._currentframe"), "2");
    p.player.call("clip.gotoAndStop", {2});
    EXPECT_EQ(p.at("clip._currentframe"), "2");
    p.player.set("clip._x", 50);
    p.player.set("clip._xscale", 200);
    p.player.advance();
    EXPECT_EQ(p.at("clip._x"), "50");  // its timeline does not take it back
    EXPECT_NEAR(p.player.root().children.begin()->second->matrix().a, 2, 1e-9);
    p.player.call("clip.duplicateMovieClip", {"other", 3});
    EXPECT_EQ(p.at("other._x"), "50");
    p.player.call("other.removeMovieClip");
    EXPECT_EQ(p.at("other"), "undefined");
    EXPECT_EQ(p.at("clip"), "_level0.clip");
}

TEST(GfxPlayer, TextsCanBeSetAndTheGameIsAsked) {
    Code ask;
    ask.let("got", [](Code& c) { c.push("hello").push("greet").push(2).var("flash").get("external").get("ExternalInterface").push("call").op(0x52); });
    Played p(movie({text_field(3, "before"), place(1, 3, "title"), script(ask), tag(1)}));
    ASSERT_EQ(p.asked.size(), 1u);
    EXPECT_EQ(p.asked[0], "greet:hello");
    EXPECT_EQ(p.at("got"), "answer");
    EXPECT_EQ(p.at("title.text"), "before");
    EXPECT_FALSE(p.player.root().children.begin()->second->text);
    p.player.run_line("title.text = \"after \\\"it\\\"\";");
    EXPECT_EQ(p.at("title.text"), "after \"it\"");
    p.player.set("title.htmlText", "<b>a</b> &lt; b<br>c");
    EXPECT_EQ(p.at("title.text"), "a < b\nc");
    EXPECT_EQ(p.player.root().children.begin()->second->text->text, "<b>a</b> &lt; b<br>c");
    p.player.set("title.htmlText", "<p align=\"left\"><font size=\"24\" color='#FF0000'>a</font></p>");
    p.player.run_line("title.setTextFormat({size: 9})");
    EXPECT_EQ(p.at("title.htmlText"), "<p align=\"left\"><font color='#FF0000'>a</font></p>");
    EXPECT_EQ(p.at("title.textHeight"), "10.8");  // nobody measures here: 1.2 times the size
    EXPECT_EQ(p.player.text_of(p.player.run_line("list = [1, {a: 'x'}, true]")), "1,[object Object],true");
    EXPECT_EQ(p.at("list.1.a"), "x");
    EXPECT_THROW(p.player.run_line("title.text = "), GfxError);
    EXPECT_THROW(p.player.run_line("title.text(1"), GfxError);
    EXPECT_THROW(p.player.run_line("not_there.text = 1"), GfxError);
}

TEST(GfxPlayer, ErrorsAreCaughtOrWrittenDownAndNothingRunsForEver) {
    Code c;
    // try { throw "oops"; } catch (e) { caught = e; }
    const Code thrown = Code().push("oops").op(0x2A), handler = Code().let("caught", [](Code& c) { c.var("e"); });
    c.op(0x8F, {1, static_cast<uint8_t>(thrown.d.size()), 0, static_cast<uint8_t>(handler.d.size()), 0, 0, 0, 'e', 0});
    c.d.insert(c.d.end(), thrown.d.begin(), thrown.d.end());
    c.d.insert(c.d.end(), handler.d.begin(), handler.d.end());
    c.let("ever", [](Code& c) { c.function({}, Code().jump(0x99, -5)); });
    c.let("deep", [](Code& c) { c.function({}, Code().push(0).push("deep").op(0x3D).op(0x17)); });
    c.let("late", [](Code& c) { c.push("yes"); });
    Played p(movie({script(c), tag(1)}));
    EXPECT_EQ(p.at("caught"), "oops");
    EXPECT_EQ(p.at("late"), "yes");
    EXPECT_TRUE(p.player.log().empty());
    p.player.call("ever");
    EXPECT_EQ(p.at("late"), "yes");
    p.player.call("deep");  // comes back by itself, after 255 calls
    ASSERT_EQ(p.player.log().size(), 2u);
    EXPECT_NE(p.player.log()[0].find("does not end"), std::string::npos);
    EXPECT_NE(p.player.log()[1].find("255"), std::string::npos);
    EXPECT_EQ(p.at("late"), "yes");  // and it goes on
    p.player.call("nobody");
    EXPECT_EQ(p.player.log().size(), 3u);
}

TEST(GfxPlayer, ReadsXmlAndGivesWindowsTheirOwnRoot) {
    Code c;
    c.let("doc", [](Code& c) { c.push("<hud a='1'>\n <w n='x'>5</w><w/></hud>").push(1).push("XML").op(0x40); });
    c.let("hud", [](Code& c) { c.var("doc").get("firstChild"); });
    c.let("cast", [](Code& c) { c.var("hud").push(1).push("XMLNode").op(0x3D); });
    Played q(movie({sprite(5, 1, {{0, Code().let("mine", [](Code& c) { c.var("_root"); })}}), place(1, 5, "window"), script(c), tag(1)}));
    EXPECT_EQ(q.at("hud.nodeName"), "hud");
    EXPECT_EQ(q.at("hud.attributes.a"), "1");
    EXPECT_EQ(q.at("hud.childNodes.length"), "3");  // blanks count until ignoreWhite
    EXPECT_EQ(q.at("hud.childNodes.1.firstChild.nodeValue"), "5");
    EXPECT_EQ(q.at("hud.childNodes.1.nextSibling.nodeName"), "w");
    EXPECT_EQ(q.at("hud.childNodes.1.nextSibling.firstChild"), "null");
    EXPECT_EQ(q.at("cast.nodeType"), "1");
    q.player.run_line("doc.ignoreWhite = true");
    q.player.run_line("doc.parseXML('<a><b/> <c/></a>')");
    EXPECT_EQ(q.at("doc.firstChild.childNodes.length"), "2");
    EXPECT_EQ(q.at("window.mine"), "_level0");
    q.player.run_line("window._lockroot = true");
    EXPECT_EQ(q.at("window._root"), "_level0.window");
    EXPECT_EQ(q.at("window._level0"), "_level0");
}

TEST(GfxPlayer, WithTakesVariablesAndMethodsFromTheThing) {
    Code c;
    const Code inside = Code().push(0).push("getDepth").op(0x3D).push("depth_there").op(0x4D).op(0x1D).push("name_there").var("_name").op(0x1D);
    c.var("window").op(0x94, {static_cast<uint8_t>(inside.d.size()), 0});
    c.d.insert(c.d.end(), inside.d.begin(), inside.d.end());
    c.let("after", [](Code& c) { c.var("_name"); });
    Played p(movie({sprite(5, 1, {}), place(3, 5, "window"), script(c), tag(1)}));
    EXPECT_EQ(p.at("depth_there"), "-16381");
    EXPECT_EQ(p.at("name_there"), "window");
    EXPECT_EQ(p.at("after"), "");
}

TEST(GfxPlayer, SaysWhatTheGameCanCall) {
    Code c;
    c.let("Show", [](Code& c) { c.function({"params", "more"}, Code().let("title", [](Code& c) { c.var("params").get("text"); }).let("n", [](Code& c) { c.var("params").get("count"); }).let("m", [](Code& c) { c.var("more").get("else"); })); });
    c.let("number", [](Code& c) { c.push(3); });
    Played p(movie({script(c), tag(1)}));
    const auto f = p.player.functions();
    ASSERT_EQ(f.size(), 1u);
    EXPECT_EQ(f[0].name, "Show");
    EXPECT_EQ(f[0].parameters, (std::vector<std::string>{"params", "more"}));
    EXPECT_EQ(f[0].members, (std::vector<std::string>{"text", "count"}));
    p.player.run_line("Show({text: \"Hi\", count: 2})");
    EXPECT_EQ(p.at("title"), "Hi");
    EXPECT_EQ(p.at("n"), "2");
}

TEST(GfxPlayer, TimersFramesAndTheMouse) {
    Code c;
    c.let("ticks", [](Code& c) { c.push(0); });
    c.let("tick", [](Code& c) { c.function({}, Code().let("ticks", [](Code& c) { c.var("ticks").push(1).op(0x47); })); });
    c.let("id", [](Code& c) { c.push(100).var("tick").push(2).push("setInterval").op(0x3D); });
    c.let("frames", [](Code& c) { c.push(0); });
    c.let("onEnterFrame", [](Code& c) { c.function({}, Code().let("frames", [](Code& c) { c.var("frames").push(1).op(0x47); })); });
    Played p(movie({sprite(5, 1, {}), place(1, 5, "button"), script(c), tag(1)}));
    for (int i = 0; i < 31; ++i) p.player.advance();
    EXPECT_EQ(p.at("frames"), "31");
    EXPECT_EQ(p.at("ticks"), "10");
    p.player.run_line("clearInterval(id)");
    for (int i = 0; i < 10; ++i) p.player.advance();
    EXPECT_EQ(p.at("ticks"), "10");

    p.player.run_line("button.beginFill(255)");
    for (const char* l : {"button.moveTo(10, 10)", "button.lineTo(30, 10)", "button.lineTo(30, 30)", "button.lineTo(10, 30)", "button.endFill()"}) p.player.run_line(l);
    EXPECT_EQ(p.at("button._width"), "20");
    for (const char* l : {"button._width = 0", "button._width = -5", "button._width = 40"}) p.player.run_line(l);
    EXPECT_EQ(p.at("button._xscale"), "200");  // also after it was nothing
    p.player.run_line("button._xscale = 100");
    p.player.run_line("button.onRollOver = tick");
    p.player.run_line("button.onRelease = tick");
    p.player.mouse_move(5, 5);
    EXPECT_EQ(p.at("ticks"), "10");
    p.player.mouse_move(20, 20);
    EXPECT_EQ(p.at("ticks"), "11");
    p.player.mouse_button(true);
    p.player.mouse_button(false);
    EXPECT_EQ(p.at("ticks"), "12");
    p.player.mouse_button(true);
    p.player.mouse_move(100, 100);
    p.player.mouse_button(false);  // outside
    EXPECT_EQ(p.at("ticks"), "12");
}

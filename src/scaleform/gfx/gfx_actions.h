#pragma once
// gfx_actions.h — the ActionScript 2 code of a movie: its actions, as a listing, and as source.
//
// The code is what follows the sprite's ID in a DoInitAction tag, or all of a DoAction tag
// (GfxScript::code_offset). Strings are the file's bytes.

#include "scaleform/gfx/gfx_types.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace lu::assets {

struct GfxPushValue {
    enum class Kind { String, Float, Null, Undefined, Register, Bool, Double, Int, Constant } kind = Kind::Undefined;
    std::string text;    // String
    double number = 0;   // Float, Double, Int; Bool: 0 or 1; Register and Constant: which one
    bool operator==(const GfxPushValue&) const = default;
};

struct GfxAction {
    size_t offset = 0, end = 0;               // in the code
    uint8_t code = 0;
    std::vector<GfxPushValue> values;         // 0x96 push
    std::vector<std::string> strings;         // 0x88: the constant pool; 0x83, 0x8b, 0x8c: their texts
    size_t target = 0;                        // 0x99 and 0x9d: where the jump goes
    // Else the action's own numbers in order. 0x94 with: the size of its body. 0x8f try: flags and the
    // sizes of try, catch and finally, then the register if flag 4 is set (else strings holds the name).
    std::vector<uint32_t> numbers;
    struct Function {                         // 0x9b and 0x8e
        std::string name;
        std::vector<std::pair<uint8_t, std::string>> parameters;  // register (0: a variable), name
        uint8_t registers = 0;
        uint16_t flags = 0;
        size_t size = 0;                      // the body's; it follows the action
    };
    std::optional<Function> function;
};

// All actions, those of function bodies included. Throws GfxError where the code can't be read.
std::vector<GfxAction> gfx_actions(std::span<const uint8_t> code);

// One line for each action, with Scaleform's names for them (GFxDisasm::LogDisasm), jumps as labels
// and bodies indented. Throws GfxError.
std::vector<std::string> gfx_disassemble(std::span<const uint8_t> code);

// ActionScript 2 source. The code does not keep comments, the names of local variables in registers
// (_loc1_ and so on) or how it was laid out. A function that does not have a shape the Flash compilers
// make is shown as its actions, in comments, and `complete` is false; so is code that can't be read.
struct GfxSource {
    std::vector<std::string> lines;
    bool complete = true;
};
GfxSource gfx_decompile(std::span<const uint8_t> code);

} // namespace lu::assets

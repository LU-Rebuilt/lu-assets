#pragma once

#include <cstdint>

namespace lu::assets::havok {

// hkUFloat8: an unsigned float packed into one byte as an index into a fixed
// table of 256 values from 0 to 1e6 (hkUFloat8_intToReal, 0x014ecba0 in the
// 1.10.64 client). From Havok 5.1, hkMotionState::maxLinearVelocity and
// maxAngularVelocity are saved this way; LU's files hold 127 (202.8) for both.
float HkUFloat8ToReal(uint8_t code);

// hkUFloat8::operator=(float) (0x00ad3670): values below 0.01 give 0,
// otherwise the first table entry that is not smaller than the value.
uint8_t HkUFloat8FromReal(float value);

} // namespace lu::assets::havok

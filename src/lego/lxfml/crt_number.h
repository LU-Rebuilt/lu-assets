#pragma once
// crt_number.h — a number as printf("%.17G") of Microsoft's older C runtimes writes it.
//
// Those runtimes do not round correctly. They bring the number below 1 by multiplying it with a power
// of ten, in an 80-bit product whose lowest partial products are left out, and take 18 digits from it.
// So a number that lies exactly between two 17-digit ones goes up or down with the lost bits. LXFML
// files were written that way.

#include <string>

namespace lu::assets {

std::string crt_number_g17(double value);

} // namespace lu::assets

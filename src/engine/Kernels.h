// Per-netlist factorisation and substitution, generated at build time by tools/gen_kernels.cpp from each netlist's
// planned sparse elimination: straight-line code with fixed positions, doing exactly the generic path's arithmetic.
#pragma once
#include <cstdint>

namespace defbox {

struct Kernel {
    const char* name;                          // the netlist's file stem
    uint64_t signature;                        // Circuit::planSignature() of the plan it was generated from
    bool (*factor)(double* lu, double* pinv);  // false on a tiny pivot (then the dense fallback runs)
    void (*subst)(const double* lu, const double* pinv, const double* b, double* xn);
};

// The generated kernel for a plan with this signature, or nullptr (a netlist whose structure changed, or the
// generator's own build, which links KernelsNone.cpp).
const Kernel* findKernel(uint64_t signature);

} // namespace defbox

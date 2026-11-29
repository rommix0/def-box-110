#pragma once
#include <limits>
#include "Kernels.h"
#include <cstdint>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace defbox {

// The default simulation rate (Tuning::simRate); the engine resamples to the host rate. 96 kHz: by ear the same
// as 192 kHz (A/B, all six voices; bands to 16 kHz within 0.5 dB) at about 70% of the cost.
constexpr double kSimRate = 96000.0;

// A netlist value with an optional SPICE suffix in any case: f p n u k meg (a bare m is rejected). false if it
// doesn't parse. Netlists and the tools share it.
bool parseValue(const std::string& t, double& v);

// Replaces one part's value at load: R ohms, C farads, Q betaF, D saturation current, INV threshold volts.
struct PartOverride { std::string name; double value; };

// A small modified-nodal-analysis circuit solver for the voicing board's blocks.
// Netlist: one element per line, '*' comment lines, ';' inline comments, SPICE value suffixes
// f p n u k meg (a bare 'm' is rejected: on a schematic "2.2M" means mega, in SPICE it means milli).
//   R<name> a b value            resistor
//   C<name> a b value            capacitor (trapezoidal)
//   D<name> anode cathode [D]    diode (Shockley)
//   Q<name> c b e NPN|PNP [bf=<beta>]   transistor (Ebers-Moll); bf overrides the model's for this one
//   V<name> plus minus volts     DC source; setSource() changes it
//   X<name> inp inn out OPAMP    op-amp half: gain a0, one pole at gbw/a0, output held inside [vlo, vhi]
//   .model NPN|PNP|D|OPAMP key=value ...   model parameters (is bf br | is n | a0 gbw vlo vhi)
//   TRIG <name> plus minus idleVolts       CPU trigger line: a V source the block drives (0 V while pulsed)
//   NOISE <name> plus minus                register output: a V source whose steps are band-limited
//   INV <name> in out vdd=<V> [vth=<V>] [rout=<ohms>]   4069 gate: out = vdd while v(in) < vth (default vdd/2),
//                                          else 0, through rout (default 400); the input draws no current
// NOISE steps get a two-sample polyBLEP residual and therefore run one sample late. A step in which an INV
// switches is solved in two parts split at the crossing, so the gate edge is exactly timed.
// Node 0 is ground. Each sample is solved by Newton's method, warm-started from the last.
class Circuit {
public:
    // Parses, applies overrides and builds the solver at sample rate sr. Allocates. On failure returns false and
    // sets *err to "line N: <reason>" (or "override <name>: ...").
    bool load(std::string_view netlist, double sr = kSimRate, const std::vector<PartOverride>& ov = {}, std::string* err = nullptr);
    void reset();                              // DC operating point (capacitors open), then history from it
    void step();                               // one sample
    double v(int node) const { return node > 0 ? x[node - 1] : 0.0; }
    int node(std::string_view name) const;     // -1 if absent
    int source(std::string_view name) const;   // V, TRIG or NOISE element; -1 if absent
    // New value. For a NOISE source, frac (0-1) says the step happened that fraction of a sample before
    // the next step's time; V and TRIG sources change at once.
    void setSource(int idx, double volts, double frac = 0.0);
    double value(std::string_view part) const; // after overrides; NaN if absent
    int sourceCount() const { return (int)src.size(); }
    double sourceValue(int idx) const { return src[idx].v; }
    bool dcConverged() const { return dcOk; }
    long long iterations() const { return nIter; }
    long long capHits() const { return nCap; }
    long long factorisations() const { return nFact; } // matrix factorisations (dense or sparse)
    int nodeCount() const { return (int)nodeNames.size(); }
    // true: always the dense solver with partial pivoting (null tests for the sparse one).
    void setReference(bool r) { reference = r; }
    // Tests: the fast (sparse) assembly equals the full one on every planned entry, at the current state.
    bool checkAssembly() const;
    // The planned elimination runs as build-time generated code (Kernels.h) when one matches this plan.
    bool generated() const { return sparseOk && kernel != nullptr && useKernel; }
    void setGenerated(bool on) { useKernel = on; } // tests: false runs the generic planned elimination
    bool hasPlan() const { return sparseOk; }
    uint64_t planSignature() const;            // a hash of the planned elimination's structure
    // C++ source of factor_<id>() and subst_<id>() for this plan (tools/gen_kernels.cpp).
    std::string kernelSource(const std::string& id) const;
    const std::string& nodeName(int n) const { return nodeNames[n]; }

private:
    struct Res { std::string name; int a, b; double r; };
    struct Cap { std::string name; int a, b; double c, geq = 0, v = 0, i = 0; };
    // e*: exp(junction voltage / slope) at the last assembly's linearisation point, reused by solve()'s check.
    // k*: a junction voltage solve()'s check evaluated exp() at, and that value (NaN key: none), reused by the next
    // assembly when it linearises at exactly that voltage.
    struct Dio { std::string name; int a, k; double is = 2.5e-9, n = 1.75, vd = 0, isOv = -1, vc = 0, e = 1,
                 kv = std::numeric_limits<double>::quiet_NaN(), ke = 0; };
    struct Bjt { std::string name; int c, b, e; double s; double is = 1e-14, bf = 200, br = 4, vbe = 0, vbc = 0, bfOv = -1, vc = 0, ef = 1, er = 1,
                 kbe = std::numeric_limits<double>::quiet_NaN(), keBe = 0, kbc = std::numeric_limits<double>::quiet_NaN(), keBc = 0; };
    struct Src { std::string name; int p, m, row; double v; bool blep = false; double level = 0, corr = 0; };
    struct Inv { std::string name; int in, src; double vdd, vth, vinPrev = 0; bool high = true; };
    struct Amp { std::string name; int inp, inn, out, p, row; double vpLin = 0; };

    int nodeIndex(const std::string& name);    // creates
    bool solve(bool dc, int maxIter);          // Newton; true if converged
    void assemble(bool dc, bool sparse = false);
    bool luSolve();                            // dense, partial pivoting (the reference path and the fallback)
    void buildSparse();                        // plans the sparse elimination once, at load
    bool sparseSolve();                        // the planned elimination; false on a tiny pivot
    bool inLinear(double vp) const;            // an op-amp's pole voltage is inside the limiter's linear part

    double h = 1.0 / kSimRate;
    std::vector<std::string> nodeNames { "0" };
    std::vector<Res> res; std::vector<Cap> cap; std::vector<Dio> dio; std::vector<Bjt> bjt;
    std::vector<Src> src; std::vector<Amp> amp; std::vector<Inv> inv;
    bool invUpdate(bool atReset);          // true if a gate flipped
    void flip(Inv& g);
    int firstCrossing(double& frac) const;
    void setH(double hh, bool backward);
    void buildStampBase();                     // the planned entries' constant part at the current step size
    bool be = false;                           // capacitors use backward Euler (the sub-step after an edge)
    void capUpdate();
    bool subStep(double hh, int depth);
    void saveState();
    void restoreState();
    std::vector<double> xSave, jSave;
    bool predict();                            // true if it moved the starting point
    void restart();
    std::vector<double> xPrev, jStart;         // the last solution before predict(), then this sample's start
    std::vector<double> xDc, jDc, full;        // the last DC solution and its junctions; source stepping's targets
    bool haveDc = false;
    bool havePrev = false;
    std::vector<char> flipped;                 // gates already switched in the current edge
    double ampA0 = 1e5, ampGbw = 3e6, ampLo = 0.7, ampHi = 5.3;
    double vcritQ = 0, vcritD = 0;
    int m = 0;                                 // unknowns
    std::vector<double> g0, a, b, x, xn;       // constant matrix part, working matrix, rhs, solution, scratch
    std::vector<int> piv;
    // Sparse elimination, planned at load: pivot k is unknown col[k] of equation row rowOf[k] (each source's and
    // op-amp's equation paired with its node's, so every pivot is structurally nonzero), in a minimum-degree
    // order; the elimination then touches only the planned (filled) entries of a.
    // The planned entries live in lu (one value each, in the order of resetOff); pivOff, uOff, LEnt::off and lUpd
    // index lu. idxOfOff maps a dense offset (row * m + col) to its lu index, or -1 if not planned.
    struct LEnt { int i, off, uBegin; };       // below-pivot entry: pivot row i, its lu index, start of its update indices
    bool sparseOk = false, reference = false;
    std::vector<int> rowOf, col, pivOff, uBegin, uCol, uOff, lBegin, lUpd;
    std::vector<LEnt> lEnt;
    std::vector<int> resetOff;
    std::vector<double> resetVal, ys, pinv;   // pinv: each pivot's reciprocal
    // The planned entries' constant part for transient steps: resetVal (g0) plus every capacitor's conductance at
    // the current step size and rule. Rebuilt only when those change. capIdx: per capacitor, the planned-entry
    // index of (a,a), (b,b), (a,b), (b,a), or -1 where a terminal is ground.
    const Kernel* kernel = nullptr;
    bool useKernel = true;
    std::vector<double> stampBase, lu;
    std::vector<int> idxOfOff;
    // lu indices of each device's matrix entries, -1 where a terminal is ground: diodes (a,a) (k,k) (a,k) (k,a);
    // transistors [row c,b,e][column b,c,e]; op-amps (row, out) (row, pole).
    std::vector<int> dioIdx, bjtIdx, ampIdx;
    std::vector<int> capIdx;
    double stampH = -1;
    bool stampBe = false;
    bool dcOk = false;
    long long nIter = 0, nCap = 0, nFact = 0;
};

} // namespace defbox

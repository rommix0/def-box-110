#include "Circuit.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <sstream>

namespace defbox {

namespace {
constexpr double kVt = 0.02585;   // thermal voltage at about 27 C
constexpr double kGmin = 1e-12;   // conductance from every node and across every junction (keeps DC solvable)
constexpr int kMaxIter = 20;      // Newton iterations per sample
constexpr double kTol = 1e-6;     // volts

std::string lower(std::string s)
{
    for (auto& ch : s) ch = (char)std::tolower((unsigned char)ch);
    return s;
}

bool parseValue(const std::string& t, double& v)
{
    const char* p = t.c_str();
    char* end = nullptr;
    v = std::strtod(p, &end);
    if (end == p) return false;
    const std::string rest = lower(end);
    if (rest.empty()) return true;
    if (rest == "f") v *= 1e-15;
    else if (rest == "p") v *= 1e-12;
    else if (rest == "n") v *= 1e-9;
    else if (rest == "u") v *= 1e-6;
    else if (rest == "k") v *= 1e3;
    else if (rest == "meg") v *= 1e6;
    else return false;                       // includes a bare "m": write "meg" or "u"
    return true;
}

// SPICE's junction-voltage limiting: big forward steps are taken on a log scale.
double pnjlim(double vnew, double vold, double vt, double vcrit)
{
    if (vnew > vcrit && std::fabs(vnew - vold) > 2 * vt) {
        if (vold > 0) {
            const double arg = 1 + (vnew - vold) / vt;
            vnew = arg > 0 ? vold + vt * std::log(arg) : vcrit;
        } else {
            vnew = vt * std::log(vnew / vt);
        }
    }
    return vnew;
}

double safeExp(double u) { return std::exp(std::min(u, 80.0)); }

// Op-amp output limiter: linear inside 90% of the range, then a tanh knee into the rails (slope-continuous).
void limiter(double vp, double lo, double hi, double& f, double& df)
{
    const double mid = 0.5 * (lo + hi), half = 0.5 * (hi - lo), k = 0.9;
    const double u = (vp - mid) / half, au = std::fabs(u);
    if (au < k) { f = vp; df = 1; return; }
    const double t = std::tanh((au - k) / (1 - k));
    f = mid + half * (u < 0 ? -1 : 1) * (k + (1 - k) * t);
    df = 1 - t * t;
}
}

int Circuit::nodeIndex(const std::string& name)
{
    if (name == "0") return 0;
    for (size_t i = 1; i < nodeNames.size(); ++i) if (nodeNames[i] == name) return (int)i;
    nodeNames.push_back(name);
    return (int)nodeNames.size() - 1;
}

int Circuit::node(std::string_view name) const
{
    for (size_t i = 0; i < nodeNames.size(); ++i) if (nodeNames[i] == name) return (int)i;
    return -1;
}

int Circuit::source(std::string_view name) const
{
    for (size_t i = 0; i < src.size(); ++i) if (src[i].name == name) return (int)i;
    return -1;
}

double Circuit::value(std::string_view part) const
{
    for (auto& r : res) if (r.name == part) return r.r;
    for (auto& c : cap) if (c.name == part) return c.c;
    for (auto& q : bjt) if (q.name == part) return q.bf;
    for (auto& d : dio) if (d.name == part) return d.is;
    for (auto& g : inv) if (g.name == part) return g.vth;
    return std::numeric_limits<double>::quiet_NaN();
}

bool Circuit::load(std::string_view netlist, double sr, const std::vector<PartOverride>& ov, std::string* err)
{
    *this = Circuit();
    h = 1.0 / sr;
    struct { double is = 1e-14, bf = 200, br = 4; } npn, pnp;
    struct { double is = 2.5e-9, n = 1.75; } dm;
    auto fail = [&](int line, const std::string& why) {
        if (err) *err = "line " + std::to_string(line) + ": " + why;
        return false;
    };

    std::istringstream in { std::string(netlist) };
    std::string raw;
    int lineNo = 0;
    while (std::getline(in, raw)) {
        ++lineNo;
        if (const auto c = raw.find(';'); c != std::string::npos) raw.resize(c);
        std::istringstream ls(raw);
        std::vector<std::string> t;
        for (std::string w; ls >> w;) t.push_back(w);
        if (t.empty() || t[0][0] == '*') continue;
        const std::string head = lower(t[0]);
        if (head == ".model") {
            if (t.size() < 2) return fail(lineNo, ".model needs a name");
            const std::string name = t[1];
            for (size_t i = 2; i < t.size(); ++i) {
                const auto eq = t[i].find('=');
                double v;
                if (eq == std::string::npos || !parseValue(t[i].substr(eq + 1), v)) return fail(lineNo, "bad parameter " + t[i]);
                const std::string k = lower(t[i].substr(0, eq));
                bool ok = true;
                if (name == "NPN" || name == "PNP") {
                    auto& md = name == "NPN" ? npn : pnp;
                    if (k == "is") md.is = v; else if (k == "bf") md.bf = v; else if (k == "br") md.br = v; else ok = false;
                } else if (name == "D") {
                    if (k == "is") dm.is = v; else if (k == "n") dm.n = v; else ok = false;
                } else if (name == "OPAMP") {
                    if (k == "a0") ampA0 = v; else if (k == "gbw") ampGbw = v; else if (k == "vlo") ampLo = v; else if (k == "vhi") ampHi = v; else ok = false;
                } else return fail(lineNo, "unknown model " + name);
                if (!ok) return fail(lineNo, "unknown parameter " + k + " for " + name);
            }
            continue;
        }
        double val = 0;
        if (t[0] == "TRIG" || t[0] == "NOISE") {
            const bool trig = t[0] == "TRIG";
            if (t.size() != (trig ? 5u : 4u) || (trig && !parseValue(t[4], val))) return fail(lineNo, "expected " + t[0] + " <name> plus minus" + (trig ? " idleVolts" : ""));
            src.push_back({ t[1], nodeIndex(t[2]), nodeIndex(t[3]), -1, trig ? val : 0.0, !trig });
            continue;
        }
        if (t[0] == "INV") {
            if (t.size() < 4) return fail(lineNo, "expected INV <name> in out vdd=<V> [vth=<V>] [rout=<ohms>]");
            double vdd = -1, vth = -1, rout = 400;
            for (size_t i = 4; i < t.size(); ++i) {
                const auto eq = t[i].find('=');
                double v;
                if (eq == std::string::npos || !parseValue(t[i].substr(eq + 1), v)) return fail(lineNo, "bad parameter " + t[i]);
                const std::string k = lower(t[i].substr(0, eq));
                if (k == "vdd") vdd = v; else if (k == "vth") vth = v; else if (k == "rout") rout = v;
                else return fail(lineNo, "unknown INV parameter " + k);
            }
            if (vdd <= 0) return fail(lineNo, "INV needs vdd=<V>");
            const int drive = nodeIndex("__inv_" + t[1]);
            src.push_back({ "__inv_" + t[1], drive, 0, -1, vdd, false });
            res.push_back({ t[1] + ".rout", drive, nodeIndex(t[3]), rout });
            inv.push_back({ t[1], nodeIndex(t[2]), (int)src.size() - 1, vdd, vth > 0 ? vth : vdd / 2 });
            continue;
        }
        const char kind = (char)std::toupper((unsigned char)t[0][0]);
        switch (kind) {
        case 'R': case 'C':
            if (t.size() != 4 || !parseValue(t[3], val) || val <= 0) return fail(lineNo, "expected " + std::string(1, kind) + "<name> a b value");
            if (kind == 'R') res.push_back({ t[0], nodeIndex(t[1]), nodeIndex(t[2]), val });
            else cap.push_back({ t[0], nodeIndex(t[1]), nodeIndex(t[2]), val });
            break;
        case 'D':
            if ((t.size() != 3 && t.size() != 4) || (t.size() == 4 && t[3] != "D")) return fail(lineNo, "expected D<name> anode cathode [D]");
            dio.push_back({ t[0], nodeIndex(t[1]), nodeIndex(t[2]) });
            break;
        case 'Q':
            if ((t.size() != 5 && t.size() != 6) || (t[4] != "NPN" && t[4] != "PNP")
                || (t.size() == 6 && (t[5].rfind("bf=", 0) != 0 || !parseValue(t[5].substr(3), val) || val <= 0)))
                return fail(lineNo, "expected Q<name> c b e NPN|PNP [bf=<beta>]");
            bjt.push_back({ t[0], nodeIndex(t[1]), nodeIndex(t[2]), nodeIndex(t[3]), t[4] == "NPN" ? 1.0 : -1.0 });
            bjt.back().bfOv = t.size() == 6 ? val : -1;
            break;
        case 'V':
            if (t.size() != 4 || !parseValue(t[3], val)) return fail(lineNo, "expected V<name> plus minus volts");
            src.push_back({ t[0], nodeIndex(t[1]), nodeIndex(t[2]), -1, val });
            break;
        case 'X':
            if (t.size() != 5 || t[4] != "OPAMP") return fail(lineNo, "expected X<name> inp inn out OPAMP");
            amp.push_back({ t[0], nodeIndex(t[1]), nodeIndex(t[2]), nodeIndex(t[3]), nodeIndex("__pole_" + t[0]), -1 });
            break;
        default:
            return fail(lineNo, "unknown element " + t[0]);
        }
    }

    for (auto& q : bjt) { const auto& md = q.s > 0 ? npn : pnp; q.is = md.is; q.bf = q.bfOv > 0 ? q.bfOv : md.bf; q.br = md.br; }
    for (auto& d : dio) { d.is = dm.is; d.n = dm.n; }
    for (const auto& o : ov) {
        bool found = false;
        for (auto& r : res) if (r.name == o.name) { r.r = o.value; found = true; }
        for (auto& c : cap) if (c.name == o.name) { c.c = o.value; found = true; }
        for (auto& q : bjt) if (q.name == o.name) { q.bf = o.value; found = true; }
        for (auto& d : dio) if (d.name == o.name) { d.is = o.value; found = true; }
        for (auto& g : inv) if (g.name == o.name) { g.vth = o.value; found = true; }
        if (!found) { if (err) *err = "override " + o.name + ": no such part"; return false; }
    }
    // Op-amp pole: 1 S to ground with a capacitor sets the corner at gbw / a0; the gain stage drives it.
    for (auto& p : amp) {
        res.push_back({ p.name + ".pole_r", p.p, 0, 1.0 });
        cap.push_back({ p.name + ".pole_c", p.p, 0, 1.0 / (2 * 3.14159265358979323846 * ampGbw / ampA0) });
    }

    const int nNodes = (int)nodeNames.size() - 1;
    m = nNodes;
    for (auto& s : src) s.row = m++;
    for (auto& p : amp) p.row = m++;
    for (auto& c : cap) c.geq = 2 * c.c / h;

    // Constant part: resistors, gmin, source incidence, op-amp gain stages.
    g0.assign((size_t)m * m, 0.0);
    auto at = [&](int r, int c) -> double& { return g0[(size_t)r * m + c]; };
    auto stampG = [&](int na, int nb, double g) {
        if (na > 0) at(na - 1, na - 1) += g;
        if (nb > 0) at(nb - 1, nb - 1) += g;
        if (na > 0 && nb > 0) { at(na - 1, nb - 1) -= g; at(nb - 1, na - 1) -= g; }
    };
    for (int i = 0; i < nNodes; ++i) at(i, i) += kGmin;
    for (auto& r : res) stampG(r.a, r.b, 1.0 / r.r);
    for (auto& s : src) {
        if (s.p > 0) { at(s.p - 1, s.row) += 1; at(s.row, s.p - 1) += 1; }
        if (s.m > 0) { at(s.m - 1, s.row) -= 1; at(s.row, s.m - 1) -= 1; }
    }
    for (auto& p : amp) {
        if (p.inp > 0) at(p.p - 1, p.inp - 1) -= ampA0;
        if (p.inn > 0) at(p.p - 1, p.inn - 1) += ampA0;
        if (p.out > 0) at(p.out - 1, p.row) += 1;   // the output branch current leaves the out node
    }
    a.assign((size_t)m * m, 0.0);
    b.assign(m, 0.0);
    x.assign(m, 0.0);
    xn.assign(m, 0.0);
    xSave.assign(m, 0.0);
    jSave.assign(dio.size() + 2 * bjt.size(), 0.0);
    flipped.assign(inv.size(), 0);
    piv.assign(m, 0);
    reset();
    return true;
}

void Circuit::assemble(bool dc)
{
    a = g0;
    std::fill(b.begin(), b.end(), 0.0);
    auto at = [&](int r, int c) -> double& { return a[(size_t)r * m + c]; };
    for (auto& s : src) b[s.row] = s.v;
    if (!dc) {
        for (auto& c : cap) {
            const double ieq = be ? c.geq * c.v : c.geq * c.v + c.i;
            if (c.a > 0) { at(c.a - 1, c.a - 1) += c.geq; b[c.a - 1] += ieq; }
            if (c.b > 0) { at(c.b - 1, c.b - 1) += c.geq; b[c.b - 1] -= ieq; }
            if (c.a > 0 && c.b > 0) { at(c.a - 1, c.b - 1) -= c.geq; at(c.b - 1, c.a - 1) -= c.geq; }
        }
    }
    // Diodes, linearised at their (limited) junction voltages.
    for (auto& d : dio) {
        const double nvt = d.n * kVt, e = safeExp(d.vd / nvt);
        const double id = d.is * (e - 1) + kGmin * d.vd, g = d.is * e / nvt + kGmin, ieq = id - g * d.vd;
        if (d.a > 0) { at(d.a - 1, d.a - 1) += g; b[d.a - 1] -= ieq; }
        if (d.k > 0) { at(d.k - 1, d.k - 1) += g; b[d.k - 1] += ieq; }
        if (d.a > 0 && d.k > 0) { at(d.a - 1, d.k - 1) -= g; at(d.k - 1, d.a - 1) -= g; }
    }
    // Transistors: Ebers-Moll transport model in NPN form; for a PNP every junction voltage and current flips
    // sign, and the node Jacobian comes out the same.
    for (auto& q : bjt) {
        const double ef = safeExp(q.vbe / kVt), er = safeExp(q.vbc / kVt);
        const double iF = q.is * (ef - 1), iR = q.is * (er - 1);
        const double gF = q.is * ef / kVt, gR = q.is * er / kVt;
        const double ic = iF - iR * (1 + 1 / q.br) - kGmin * q.vbc;
        const double ib = iF / q.bf + iR / q.br + kGmin * (q.vbe + q.vbc);
        const double dIcBe = gF, dIcBc = -gR * (1 + 1 / q.br) - kGmin;
        const double dIbBe = gF / q.bf + kGmin, dIbBc = gR / q.br + kGmin;
        // Current into each terminal (from its node), and its derivative by (vb, vc, ve).
        const int nd[3] = { q.c, q.b, q.e };
        const double cur[3] = { q.s * ic, q.s * ib, -q.s * (ic + ib) };
        const double jac[3][3] = {
            { dIcBe + dIcBc, -dIcBc, -dIcBe },                                   // collector: d/dvb, d/dvc, d/dve
            { dIbBe + dIbBc, -dIbBc, -dIbBe },                                   // base
            { -(dIcBe + dIcBc + dIbBe + dIbBc), dIcBc + dIbBc, dIcBe + dIbBe },  // emitter
        };
        const int by[3] = { q.b, q.c, q.e };
        const double vby[3] = { v(q.b), v(q.c), v(q.e) };
        // Linearisation point in node voltages consistent with the limited junction voltages.
        const double vbL = vby[0], vcL = vbL - q.s * q.vbc, veL = vbL - q.s * q.vbe;
        const double vlin[3] = { vbL, vcL, veL };
        for (int t = 0; t < 3; ++t) {
            if (nd[t] <= 0) continue;
            double rhs = cur[t];
            for (int k = 0; k < 3; ++k) {
                rhs -= jac[t][k] * vlin[k];
                if (by[k] > 0) at(nd[t] - 1, by[k] - 1) += jac[t][k];
            }
            b[nd[t] - 1] -= rhs;
        }
        (void)vby;
    }
    // Op-amp outputs: v_out = limit(v_pole), linearised.
    for (auto& p : amp) {
        double f, df;
        const double vp = v(p.p);
        limiter(vp, ampLo, ampHi, f, df);
        if (p.out > 0) at(p.row, p.out - 1) += 1;
        at(p.row, p.p - 1) -= df;
        b[p.row] = f - df * vp;
    }
}

bool Circuit::luSolve()
{
    for (int k = 0; k < m; ++k) {
        int p = k;
        double best = std::fabs(a[(size_t)k * m + k]);
        for (int r = k + 1; r < m; ++r) {
            const double v2 = std::fabs(a[(size_t)r * m + k]);
            if (v2 > best) { best = v2; p = r; }
        }
        if (best < 1e-300) return false;
        if (p != k) {
            for (int c = 0; c < m; ++c) std::swap(a[(size_t)k * m + c], a[(size_t)p * m + c]);
            std::swap(b[k], b[p]);
        }
        const double inv = 1.0 / a[(size_t)k * m + k];
        for (int r = k + 1; r < m; ++r) {
            const double f = a[(size_t)r * m + k] * inv;
            if (f == 0) continue;
            for (int c = k + 1; c < m; ++c) a[(size_t)r * m + c] -= f * a[(size_t)k * m + c];
            b[r] -= f * b[k];
        }
    }
    for (int k = m - 1; k >= 0; --k) {
        double s = b[k];
        for (int c = k + 1; c < m; ++c) s -= a[(size_t)k * m + c] * xn[c];
        xn[k] = s / a[(size_t)k * m + k];
    }
    return true;
}

bool Circuit::solve(bool dc, int maxIter)
{
    const int nNodes = (int)nodeNames.size() - 1;
    for (int it = 0; it < maxIter; ++it) {
        assemble(dc);
        if (!luSolve()) return false;
        double dx = 0;
        for (int i = 0; i < nNodes; ++i) dx = std::max(dx, std::fabs(xn[i] - x[i]));
        x = xn;
        ++nIter;
        bool limited = false;
        for (auto& d : dio) {
            const double nvt = d.n * kVt, vc = nvt * std::log(nvt / (1.41421356 * d.is));
            const double vnew = v(d.a) - v(d.k), vl = pnjlim(vnew, d.vd, nvt, vc);
            limited |= vl != vnew;
            d.vd = vl;
        }
        for (auto& q : bjt) {
            const double vc = kVt * std::log(kVt / (1.41421356 * q.is));
            const double be = q.s * (v(q.b) - v(q.e)), bc = q.s * (v(q.b) - v(q.c));
            const double beL = pnjlim(be, q.vbe, kVt, vc), bcL = pnjlim(bc, q.vbc, kVt, vc);
            limited |= beL != be || bcL != bc;
            q.vbe = beL; q.vbc = bcL;
        }
        if (dx < kTol && !limited) return true;
    }
    return false;
}

// 4069 gates at reset (no time axis): one disagreeing gate flips per pass.
bool Circuit::invUpdate(bool /*atReset*/)
{
    for (auto& g : inv) {
        if ((v(g.in) < g.vth) == g.high) continue;
        flip(g);
        return true;
    }
    return false;
}

void Circuit::flip(Inv& g)
{
    g.high = !g.high;
    src[g.src].v = src[g.src].level = g.high ? g.vdd : 0.0;
}

// The disagreeing gate whose input crossed its threshold earliest in the step just solved; frac is how far
// before the step's end (0-1). -1 if every gate agrees. A gate that disagrees without a crossing gets the end.
int Circuit::firstCrossing(double& frac) const
{
    int best = -1;
    frac = -1;
    for (size_t i = 0; i < inv.size(); ++i) {
        const auto& g = inv[i];
        const double vin = v(g.in);
        if ((vin < g.vth) == g.high) continue;
        double f = 1e-4;                       // no crossing seen (two edges in one sample): at the step's end
        if ((g.vinPrev < g.vth) != (vin < g.vth) && vin != g.vinPrev) f = (vin - g.vth) / (vin - g.vinPrev);
        if (f > frac) { frac = f; best = (int)i; }
    }
    return best;
}

// Sub-step length hh; backward Euler (after a discontinuity, where the trapezoidal rule would average in the
// capacitor current from before the jump) or trapezoidal.
void Circuit::setH(double hh, bool backward)
{
    be = backward;
    for (auto& c : cap) c.geq = (be ? 1 : 2) * c.c / hh;
}

void Circuit::capUpdate()
{
    for (auto& c : cap) {
        const double vn = v(c.a) - v(c.b);
        c.i = be ? c.geq * (vn - c.v) : c.geq * (vn - c.v) - c.i;
        c.v = vn;
    }
}

void Circuit::saveState()
{
    xSave = x;
    for (size_t i = 0; i < dio.size(); ++i) jSave[i] = dio[i].vd;
    for (size_t i = 0; i < bjt.size(); ++i) { jSave[dio.size() + 2 * i] = bjt[i].vbe; jSave[dio.size() + 2 * i + 1] = bjt[i].vbc; }
}

void Circuit::restoreState()
{
    x = xSave;
    for (size_t i = 0; i < dio.size(); ++i) dio[i].vd = jSave[i];
    for (size_t i = 0; i < bjt.size(); ++i) { bjt[i].vbe = jSave[dio.size() + 2 * i]; bjt[i].vbc = jSave[dio.size() + 2 * i + 1]; }
}

void Circuit::reset()
{
    for (auto& s : src) if (s.blep) { s.v = s.level; s.corr = 0; }   // a NOISE source starts at its set level
    for (auto& g : inv) { g.high = true; src[g.src].v = src[g.src].level = g.vdd; }
    // Op-amps start mid-rail: from 0 V their limiter would start saturated, with no slope for Newton to follow.
    auto start = [&] {
        std::fill(x.begin(), x.end(), 0.0);
        for (auto& p : amp) { x[p.p - 1] = 0.5 * (ampLo + ampHi); if (p.out > 0) x[p.out - 1] = x[p.p - 1]; }
        for (auto& d : dio) d.vd = 0;
        for (auto& q : bjt) q.vbe = q.vbc = 0;
    };
    start();
    dcOk = solve(true, 200);
    if (!dcOk) {                                // source stepping
        std::vector<double> full;
        for (auto& s : src) full.push_back(s.v);
        start();
        dcOk = true;
        for (int k = 1; k <= 20 && dcOk; ++k) {
            for (size_t i = 0; i < src.size(); ++i) src[i].v = full[i] * k / 20.0;
            dcOk = solve(true, 200);
        }
        for (size_t i = 0; i < src.size(); ++i) src[i].v = full[i];
    }
    // Settle the gates one at a time (all at once, a ring of gates flips in lockstep forever).
    for (int pass = 0; pass < 2 * (int)inv.size() + 1; ++pass) { invUpdate(true); solve(true, 200); }
    for (auto& g : inv) g.vinPrev = v(g.in);
    for (auto& c : cap) { c.v = v(c.a) - v(c.b); c.i = 0; }
}

// A 4069 gate switches in nanoseconds. A step in which gates switch is cut at each crossing (found by linear
// interpolation of the gate's input), in time order, so the circuit sees exactly timed edges and its own filters
// do the band-limiting. At each edge the chain of gates it sets off settles at that instant, and the trapezoidal
// rule restarts from the capacitor currents just after the jump.
void Circuit::step()
{
    if (inv.empty()) {
        if (!solve(false, kMaxIter)) ++nCap;
        capUpdate();
    } else {
        double left = 1.0;                       // part of the sample still to solve
        for (int event = 0; event <= (int)inv.size() + 1; ++event) {
            saveState();
            setH(h * left, false);
            if (!solve(false, kMaxIter)) ++nCap;
            double f;
            const int gi = firstCrossing(f);
            if (gi < 0 || event == (int)inv.size() + 1) { capUpdate(); break; }
            f = std::clamp(f, 1e-4, 1 - 1e-4);
            restoreState();
            setH(h * left * (1 - f), false);
            if (!solve(false, kMaxIter)) ++nCap;
            capUpdate();
            for (auto& g : inv) g.vinPrev = v(g.in);
            // The chain settles at the edge's instant: a vanishing backward-Euler step holds every capacitor; a
            // gate flipped in this edge can't flip back (its input sits right at its threshold).
            std::fill(flipped.begin(), flipped.end(), 0);
            flip(inv[gi]);
            flipped[gi] = 1;
            setH(h * 1e-6, true);
            saveState();
            for (size_t pass = 0; pass <= inv.size(); ++pass) {
                if (!solve(false, kMaxIter)) ++nCap;
                int next = -1;
                for (size_t k = 0; k < inv.size() && next < 0; ++k)
                    if (!flipped[k] && (v(inv[k].in) < inv[k].vth) != inv[k].high) next = (int)k;
                if (next < 0) break;
                flip(inv[next]);
                flipped[next] = 1;
                restoreState();
            }
            for (auto& c : cap) c.i = c.geq * (v(c.a) - v(c.b) - c.v);
            restoreState();
            left *= f;
        }
        setH(h, false);
        for (auto& g : inv) g.vinPrev = v(g.in);
    }
    for (auto& s : src) if (s.blep) { s.v = s.level + s.corr; s.corr = 0; }
}

// Band-limited sources run one sample late: s.v is the ideal level one sample ago plus its polyBLEP residual.
// A step of d that happened frac before the next step's time adds d frac^2 / 2 to that (pre-edge) sample and
// -d (1 - frac)^2 / 2 to the following one.
void Circuit::setSource(int idx, double volts, double frac)
{
    if (idx < 0 || idx >= (int)src.size()) return;
    auto& s = src[idx];
    if (!s.blep) { s.v = volts; return; }
    const double d = volts - s.level;
    if (d == 0) return;
    s.v += d * frac * frac / 2;
    s.corr -= d * (1 - frac) * (1 - frac) / 2;
    s.level = volts;
}

} // namespace defbox

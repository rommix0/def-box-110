#pragma once

namespace defbox {

// Output section. Balance (VR2, 20k linear) crossfades the drums (BD + SD) against the metals
// (CH / OH / CY); the clap joins after it (R121 / C59 at the wiper). Accent: a second path in
// parallel with R118, the Q20/Q21 pair in series with the ACCENT knob (VR3), opened by the accent
// envelope (Q18 / C57 / R99, tau 47 ms); unaccented hits do not depend on the knob. Then Volume
// (VR4, A taper: squared) and Def Box 55's soft knee above 0.8.
//   main = knee(gv * (2 (1 - b) drums + 2 b metals + clap)),  gv = (1 + 2 accent env) volume^2
// (the factor 2 keeps every voice at its calibrated level at balance centre).
class OutputStage {
public:
    void prepare(double sr);
    void setControls(float balance01, float accent01, float volume01); // targets, smoothed over 10 ms
    void accentHit() { env = 1.0f; }
    // Writes this sample's accent x volume gain to *ownGain: separate outputs get accent and volume,
    // not balance.
    float process(float drums, float metals, float clap, float* ownGain);

private:
    float tb = 0.5f, ta = 0.5f, tv = 0.8f;  // targets
    float b = 0.5f, a = 0.5f, v = 0.8f;     // smoothed
    float smoothK = 1, env = 0, envK = 0;
    bool snap = true;                       // the first setControls after prepare applies at once
};

} // namespace defbox

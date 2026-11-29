// Mouse gestures on the panel's keys -> key events for Machine. No JUCE; message thread only.
// One mouse can't hold two keys, so (spec "Keys and chords"):
//   - SHIFT is sticky: clicked on its own it stays down (lit) until the next other key's release, or a second click.
//   - A latch click (right- or Ctrl-click) locks any key down until it is clicked again.
#pragma once
#include "Keys.h"
#include <cstdint>

namespace defbox {

class PanelKeys {
public:
    static constexpr int kKeys = 19;

    // Mouse down. latch: right- or Ctrl-click. Writes up to 4 events to out (offset 0); returns the count.
    int press(Key k, bool latch, KeyEvent* out)
    {
        int n = 0;
        silent = without(silent, k);                   // a fresh press: its release counts again
        if (is(latched, k) || (k == Key::Shift && sticky)) { // clicking a locked key again lets it go
            latched = without(latched, k);
            if (k == Key::Shift) sticky = false;
            silent = with(silent, k);
            up(k, out, n);
            return n;
        }
        if (latch) {
            latched = with(latched, k);
            silent = with(silent, k);
        } else if (k == Key::Shift) {
            shiftAlone = true;
        } else {
            shiftAlone = false;                        // another key while SHIFT is held: a real chord
        }
        if (!is(down, k)) {
            down = with(down, k);
            out[n++] = { 0, k, true };
        }
        return n;
    }

    // Mouse up (also outside the key). Writes up to 4 events; returns the count.
    int release(Key k, KeyEvent* out)
    {
        int n = 0;
        if (is(silent, k)) {                           // a latch click, or the click that released a locked key
            silent = without(silent, k);
            return n;
        }
        if (!is(down, k)) return n;
        if (k == Key::Shift) {
            if (shiftAlone) sticky = true;             // clicked on its own: stays down
            else up(k, out, n);
            shiftAlone = false;
            return n;
        }
        up(k, out, n);
        if (sticky) {                                  // the key SHIFT was waiting for
            sticky = false;
            up(Key::Shift, out, n);
        }
        return n;
    }

    // Every key now down goes up (the editor is closing). out: room for 19.
    int releaseAll(KeyEvent* out)
    {
        int n = 0;
        for (int i = 0; i < kKeys; ++i)
            if (is(down, (Key)i)) up((Key)i, out, n);
        latched = 0;
        silent = ~0u;                                  // the mouse-ups still to come send nothing
        sticky = shiftAlone = false;
        return n;
    }

    bool lit(Key k) const { return is(down, k); }

private:
    static uint32_t bit(Key k) { return 1u << (int)k; }
    static bool is(uint32_t m, Key k) { return (m & bit(k)) != 0; }
    static uint32_t with(uint32_t m, Key k) { return m | bit(k); }
    static uint32_t without(uint32_t m, Key k) { return m & ~bit(k); }
    void up(Key k, KeyEvent* out, int& n)
    {
        if (!is(down, k)) return;
        down = without(down, k);
        out[n++] = { 0, k, false };
    }

    uint32_t down = 0, latched = 0, silent = 0;        // silent: that key's next release sends nothing
    bool sticky = false, shiftAlone = false;
};

} // namespace defbox

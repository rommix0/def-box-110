// Tests for PanelKeys: mouse gestures on the panel's keys to key events.
#include "harness.h"
#include "Keys.h"
#include "PanelKeys.h"
#include "Sequencer.h"
#include <vector>

using namespace defbox;

namespace {
using Evs = std::vector<KeyEvent>;

Evs press(PanelKeys& p, Key k, bool latch = false)
{
    KeyEvent e[4];
    return Evs(e, e + p.press(k, latch, e));
}

Evs release(PanelKeys& p, Key k)
{
    KeyEvent e[4];
    return Evs(e, e + p.release(k, e));
}

bool same(const Evs& a, std::initializer_list<std::pair<Key, bool>> want)
{
    if (a.size() != want.size()) return false;
    size_t i = 0;
    for (auto [k, d] : want) {
        if (a[i].key != k || a[i].down != d || a[i].offset != 0) return false;
        ++i;
    }
    return true;
}
}

TEST(pk_plain)
{
    PanelKeys p;
    CHECK(same(press(p, Key::BD), { { Key::BD, true } }), "press: BD down");
    CHECK(p.lit(Key::BD), "lit while held");
    CHECK(same(release(p, Key::BD), { { Key::BD, false } }), "release: BD up");
    CHECK(!p.lit(Key::BD), "dark after");
}

TEST(pk_sticky_shift)
{
    PanelKeys p;
    CHECK(same(press(p, Key::Shift), { { Key::Shift, true } }), "SHIFT down");
    CHECK(same(release(p, Key::Shift), {}), "released alone: stays down");
    CHECK(p.lit(Key::Shift), "sticky SHIFT is lit");
    CHECK(same(press(p, Key::N4), { { Key::N4, true } }), "4 down");
    CHECK(same(release(p, Key::N4), { { Key::N4, false }, { Key::Shift, false } }), "4 up, then SHIFT up");
    CHECK(!p.lit(Key::Shift), "SHIFT dark after");
}

TEST(pk_sticky_cancel)
{
    PanelKeys p;
    press(p, Key::Shift);
    release(p, Key::Shift);
    CHECK(same(press(p, Key::Shift), { { Key::Shift, false } }), "clicking sticky SHIFT again sends SHIFT up");
    CHECK(same(release(p, Key::Shift), {}), "and that click's release sends nothing");
    CHECK(!p.lit(Key::Shift), "dark");
}

TEST(pk_shift_held_chord)
{
    PanelKeys p;
    press(p, Key::Shift);
    CHECK(same(press(p, Key::N1), { { Key::N1, true } }), "1 down while SHIFT is held");
    CHECK(same(release(p, Key::N1), { { Key::N1, false } }), "1 up only: SHIFT is still held");
    CHECK(same(release(p, Key::Shift), { { Key::Shift, false } }), "SHIFT released after a chord: up");
}

TEST(pk_latch)
{
    PanelKeys p;
    CHECK(same(press(p, Key::N7, true), { { Key::N7, true } }), "right-click: 7 down");
    CHECK(same(release(p, Key::N7), {}), "and it stays down");
    CHECK(same(press(p, Key::BD), { { Key::BD, true } }) && same(release(p, Key::BD), { { Key::BD, false } }),
          "other keys play normally meanwhile");
    CHECK(p.lit(Key::N7), "the latched key is lit");
    CHECK(same(press(p, Key::N7), { { Key::N7, false } }), "clicking it again: 7 up");
    CHECK(same(release(p, Key::N7), {}), "that release sends nothing");
    CHECK(!p.lit(Key::N7), "dark");
}

TEST(pk_release_all)
{
    PanelKeys p;
    press(p, Key::N7, true);
    press(p, Key::BD);
    press(p, Key::Shift);
    release(p, Key::Shift);                   // sticky
    KeyEvent e[19];
    const int n = p.releaseAll(e);
    bool n7 = false, bd = false, sh = false;
    for (int i = 0; i < n; ++i) {
        CHECK(!e[i].down, "every event is a release");
        n7 |= e[i].key == Key::N7;
        bd |= e[i].key == Key::BD;
        sh |= e[i].key == Key::Shift;
    }
    CHECK(n == 3 && n7 && bd && sh, "7, BD and SHIFT go up");
    for (int k = 0; k < 19; ++k) CHECK(!p.lit((Key)k), "nothing lit after");
    CHECK(p.releaseAll(e) == 0, "a second releaseAll sends nothing");
    CHECK(same(release(p, Key::BD), {}), "the mouse-up that follows sends nothing");
}

TEST(pk_drives_keys)
{
    Sequencer s;
    s.setSampleRate(48000);
    Keys k(s);
    PanelKeys p;
    Evs all;
    for (const auto& v : { press(p, Key::Shift), release(p, Key::Shift), press(p, Key::N4), release(p, Key::N4) })
        all.insert(all.end(), v.begin(), v.end());
    for (const auto& e : all) k.handle(e);
    CHECK(!s.targetPending() && k.mode() == Mode::StepWrite, "sticky SHIFT then 4: STEP WRITE");
}


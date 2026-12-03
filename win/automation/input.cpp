#include "automation/input.h"
#include "automation/overlay.h"

#include "core/str.h"

#include <string.h>

/* Behind WINVER >= 0x0500 in the headers, and the build pins 0x0400. Whether
 * Win98 HONOURS them is the question; whether the header admits they exist
 * is not. Measured: it does honour them, and reports 15000 by default. */
#ifndef SPI_GETFOREGROUNDLOCKTIMEOUT
#define SPI_GETFOREGROUNDLOCKTIMEOUT 0x2000
#define SPI_SETFOREGROUNDLOCKTIMEOUT 0x2001
#endif

typedef UINT (WINAPI *PFN_SENDINPUT)(UINT, void *, int);

/* Walk up while the window is still a CHILD. GetAncestor(GA_ROOT) would say
 * this in one call and is not usable here: GA_ROOT sits behind
 * WINVER >= 0x0500 and the build pins 0x0400, and GetAncestor itself is not
 * on 95. GetParent alone is wrong -- for a top-level window it returns the
 * OWNER, so it walks past the root and out the other side. The WS_CHILD
 * test is what stops at exactly the right window. */
HWND Input::rootOf(HWND h)
{
    while (h && (GetWindowLongA(h, GWL_STYLE) & WS_CHILD))
    {
        HWND p = GetParent(h);
        if (!p || p == h)
            break;
        h = p;
    }
    return h;
}

Input::Input()
{
    m_blocker[0] = 0;
    memset(m_held, 0, sizeof(m_held));
    memset(m_heldExt, 0, sizeof(m_heldExt));
    m_heldButtons = 0;
    /* Resolved, never imported. It is absent on 95 and on NT4 before SP3,
     * and a static import of something absent kills the image at load,
     * before WinMain, with nothing to debug. */
    HMODULE u32 = GetModuleHandleA("user32.dll");
    m_sendInput = u32 ? (void *)GetProcAddress(u32, "SendInput") : 0;
}

DWORD Input::relaxForegroundLock()
{
    DWORD before = 0;
    SystemParametersInfoA(SPI_GETFOREGROUNDLOCKTIMEOUT, 0, &before, 0);
    SystemParametersInfoA(SPI_SETFOREGROUNDLOCKTIMEOUT, 0, (void *)0,
                          SPIF_SENDCHANGE);
    return before;
}

void Input::restoreForegroundLock(DWORD previous)
{
    SystemParametersInfoA(SPI_SETFOREGROUNDLOCKTIMEOUT, 0,
                          (void *)(UINT_PTR)previous, SPIF_SENDCHANGE);
}

bool Input::isOurs(HWND target)
{
    DWORD pid = 0;
    if (!target || !IsWindow(target))
        return false;
    GetWindowThreadProcessId(target, &pid);
    return pid == GetCurrentProcessId();
}

bool Input::focusChild(HWND target)
{
    /* THE KEYBOARD FOCUS INSIDE A WINDOW, which is not the same thing as the
     * window being in front -- and the difference has now cost two callers.
     *
     * `typeText` learned it on 2026-10-02: typing into an edit box by name
     * left the box empty and reported success, because the window came
     * forward and the keystrokes went to whichever child already had focus
     * (research/measurements/keys-named-p200-20261002.txt). The step runner's
     * `type ... in:` path had the same hole until 2026-10-11, found when a
     * step list reported ok and typed nothing anywhere (BACKLOG 33). It is
     * one function now so the next caller inherits the fix.
     *
     * Returns whether the focus actually moved. The answer is only readable
     * WHILE ATTACHED -- GetFocus reports for the calling thread's input
     * queue, so asking after the detach would always say no. DETACH ALWAYS:
     * without it this thread keeps the target's input-queue state for the
     * rest of its life and poisons every later call. */
    HWND top = rootOf(target);
    if (!top || target == top)
        return true;                /* nothing to do: it IS the window */

    DWORD me = GetCurrentThreadId();
    DWORD theirs = GetWindowThreadProcessId(top, NULL);
    if (!theirs || theirs == me)
    {
        SetFocus(target);
        return GetFocus() == target;
    }
    if (!AttachThreadInput(me, theirs, TRUE))
        return false;
    SetFocus(target);
    bool took = GetFocus() == target;
    AttachThreadInput(me, theirs, FALSE);
    return took;
}

InputResult Input::focus(HWND target)
{
    if (!target || !IsWindow(target))
        return INPUT_NO_WINDOW;
    if (isOurs(target))
        return INPUT_REFUSED_SELF;

    HWND top = rootOf(target);
    if (!top)
        top = target;

    /* ASKED FIRST, before any attach. Attaching this thread's input to a
     * hung one's can stall it with it: a focus step on a wedged window
     * left gremote's ui lane unable to stop (VM test, sync B6). WM_NULL
     * with SMTO_ABORTIFHUNG answers at once for a thread 9x already knows
     * is hung, and within a second for one that is merely slow. */
    {
        DWORD_PTR alive = 0;
        if (!SendMessageTimeoutA(top, WM_NULL, 0, 0, SMTO_ABORTIFHUNG,
                                 1000, &alive))
            return INPUT_NOT_RESPONDING;
    }

    if (IsIconic(top))
        ShowWindow(top, SW_RESTORE);
    SetForegroundWindow(top);

    /* THE KEYBOARD FOCUS INSIDE THE WINDOW, not just the window.
     *
     * `SetFocus` used to run only in the fallback below -- when the window
     * refused to come forward -- so on the ordinary path a named CHILD control
     * never got focus, and the keystrokes went to whichever child already had
     * it. `typeText` then returned INPUT_OK for a control it had not typed
     * into. Measured on real hardware 2026-10-02: typing into an edit box by
     * name left the box empty and reported success, and the same call after a
     * click worked -- which is why the one live session that hit this got away
     * with it (research/measurements/keys-named-p200-20261002.txt).
     *
     * Only when the target IS a child: for a top-level window
     * SetForegroundWindow already did it, and attaching to another thread's
     * input queue is not free. DETACH always -- without it this thread keeps
     * the target's input-queue state for the rest of its life and poisons
     * every later call. */
    if (target != top)
        focusChild(target);

    if (GetForegroundWindow() != top)
    {
        /* It would not come forward on its own. Same attach, plus another go
         * at the foreground, which is the case this branch was written for. */
        DWORD me = GetCurrentThreadId();
        DWORD theirs = GetWindowThreadProcessId(top, NULL);
        if (theirs && theirs != me && AttachThreadInput(me, theirs, TRUE))
        {
            SetForegroundWindow(top);
            SetFocus(target);
            AttachThreadInput(me, theirs, FALSE);
        }
    }

    /* STILL NOT: the foreground lock. A program that started a moment ago
     * holds the front against everybody for SPI_GETFOREGROUNDLOCKTIMEOUT
     * after the last input, and the plain call and the attach both lose to
     * it -- measured on the VM 2026-10-02: `focus Notepad` refused with
     * not_foreground right after Calculator launched, and the same call
     * minutes later succeeded. The 2026-09-27 focus measurement found this
     * step redundant because nothing had just started. Relaxed for this one
     * call and put back: leaving it at 0 is a change to somebody's machine
     * that outlives us. */
    if (GetForegroundWindow() != top)
    {
        DWORD prev = relaxForegroundLock();
        DWORD me = GetCurrentThreadId();
        DWORD theirs = GetWindowThreadProcessId(top, NULL);
        bool attached = theirs && theirs != me
                     && AttachThreadInput(me, theirs, TRUE);
        SetForegroundWindow(top);
        if (target != top)
            SetFocus(target);
        if (attached)
            AttachThreadInput(me, theirs, FALSE);
        restoreForegroundLock(prev);
    }

    /* Verified, not assumed. If focus did not land, saying so is the whole
     * reason TYPE never types into the wrong window. */
    if (GetForegroundWindow() != top)
        return INPUT_NOT_FOREGROUND;
    return INPUT_OK;
}

/* Who is on top, in words the caller can pass on. A refusal that says only
 * "something is on top" leaves a model guessing between its own window, a
 * dialog it has not noticed and the screensaver. */
void Input::noteBlocker(HWND under)
{
    HWND top = rootOf(under);
    char cls[48];
    char title[64];

    m_blocker[0] = 0;
    if (!top || !IsWindow(top))
        return;
    cls[0] = 0;
    title[0] = 0;
    GetClassNameA(top, cls, sizeof(cls));
    GetWindowTextA(top, title, sizeof(title));
    if (title[0])
        rc_strf(m_blocker, sizeof(m_blocker), "%s \"%s\"", cls, title);
    else
        rc_strf(m_blocker, sizeof(m_blocker), "%s", cls);
}

InputResult Input::clickAt(HWND expect, int x, int y, bool checkOnly)
{
    m_blocker[0] = 0;
    if (expect && !IsWindow(expect))
        return INPUT_NO_WINDOW;
    if (expect && isOurs(expect))
        return INPUT_REFUSED_SELF;

    SetCursorPos(x, y);

    if (expect)
    {
        /* Occlusion falls out for free: whatever is under the point is what
         * the click will reach, so if it is not the intended control then
         * something is on top and delivering the click anyway would press
         * the wrong thing. */
        POINT p;
        p.x = x; p.y = y;
        HWND under = WindowFromPoint(p);
        if (under != expect && rootOf(under) != rootOf(expect))
        {
            /* Covered. Raise it and look again, because a person clicking
             * this control would have raised the window by clicking it --
             * refusing here told the caller to "bring the window forward
             * first" and there was nothing that could (BACKLOG 16).
             *
             * Only when covered, not on every click: an uncovered window is
             * activated by the click itself, and a foreground change nobody
             * needed is a foreground change taken from whoever is at the
             * keyboard.
             *
             * Measured on Win98 SE (research/measurements/focus-vm-20260927.txt):
             * SetForegroundWindow from a background process DOES work and
             * puts the window on top, while BringWindowToTop and
             * SetWindowPos(HWND_TOP, SWP_NOACTIVATE) are both ignored
             * across a process boundary. Activation is the only route, so
             * this goes through focus() rather than a cheaper z-order call.
             */
            InputResult raised = focus(expect);
            if (raised != INPUT_OK)
                return INPUT_OCCLUDED;

            /* The z-order settles after the call returns, so look again for
             * a bounded while rather than once. */
            int waited;
            for (waited = 0; waited < RAISE_SETTLE_MS; waited += RAISE_STEP_MS)
            {
                under = WindowFromPoint(p);
                if (under == expect || rootOf(under) == rootOf(expect))
                    break;
                Sleep(RAISE_STEP_MS);
            }

            /* Raising can move the window, so the point we measured may no
             * longer be over the control even though nothing covers it. */
            SetCursorPos(x, y);
            under = WindowFromPoint(p);
            if (under != expect && rootOf(under) != rootOf(expect))
            {
                noteBlocker(under);
                return INPUT_OCCLUDED;
            }
        }
    }

    if (checkOnly)
        return INPUT_OK;
    mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
    mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
    return INPUT_OK;
}

InputResult Input::clickWindow(HWND target)
{
    RECT r;
    if (!target || !IsWindow(target))
        return INPUT_NO_WINDOW;
    if (isOurs(target))
        return INPUT_REFUSED_SELF;
    if (!GetWindowRect(target, &r))
        return INPUT_FAILED;
    return clickAt(target, (r.left + r.right) / 2, (r.top + r.bottom) / 2);
}

void Input::tapVk(int vk, bool extended)
{
    /* The E0 extended flag matters for the arrows, Insert/Delete/Home/End
     * and the page keys: without it the numeric-pad twins are sent instead
     * and an application that distinguishes them gets the wrong one.
     *
     * VK_SNAPSHOT is the documented oddity -- MapVirtualKey returns 0 for
     * it, so the scan code is supplied by hand. */
    UINT scan = (vk == VK_SNAPSHOT) ? 0x37 : MapVirtualKeyA((UINT)vk, 0);
    DWORD flags = extended ? KEYEVENTF_EXTENDEDKEY : 0;
    keybd_event((BYTE)vk, (BYTE)scan, flags, 0);
    keybd_event((BYTE)vk, (BYTE)scan, flags | KEYEVENTF_KEYUP, 0);
}

static bool isExtendedVk(int vk)
{
    switch (vk)
    {
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
    case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
    case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK:
        return true;
    default:
        return false;
    }
}

InputResult Input::pressKey(HWND target, int vk)
{
    /* Never, on any path. On 9x the VMM owns Ctrl+Alt+Del at ring 0 so this
     * probably cannot synthesise it at all -- but it is one line, and the
     * cost of being wrong is somebody's machine restarting. */
    if (vk == VK_DELETE
        && (GetKeyState(VK_CONTROL) & 0x8000)
        && (GetKeyState(VK_MENU) & 0x8000))
        return INPUT_FAILED;

    InputResult r = focus(target);
    if (r != INPUT_OK)
        return r;
    tapVk(vk, isExtendedVk(vk));
    return INPUT_OK;
}

/* --- named keys in square brackets ---------------------------------------
 *
 * WHY THIS EXISTS. `typeText` used to be characters and nothing else, while
 * the tool that calls it advertised "plain characters plus Tab, Enter, Escape
 * and the arrow keys" -- and an arrow key is not a character, so there was no
 * way to express one. An agent asked to clear a text box reached for the
 * obvious thing, `[Delete][Delete][Delete][Delete]Tiberiu`, and got
 * `John[Delete][Delete][D` in the box and "Typed 39 characters" as the reply
 * (live session, 2026-10-02). It did exactly what it was told and the reply
 * was true; neither helped.
 *
 * `[` AS THE BRACKET, not `{` as SendKeys uses, because `[` is what a model
 * actually reaches for unprompted -- that is where the measurement above came
 * from. `{Name}` is accepted as well for the same reason in reverse: SendKeys
 * is the convention most likely to have been learned. `[[` is a literal `[`.
 */

/* How a named key is sent, beyond its VK. 9x cannot address a right-hand
 * modifier by VK, so the side is the scan code or the E0 flag. */
enum
{
    KN_EXT    = 1,      /* E0: right Ctrl/Alt, Win keys, keypad Enter/Divide */
    KN_RSHIFT = 2,      /* scan 0x36, the right Shift */
    KN_ALTGR  = 4,      /* Ctrl + right Alt, which is what AltGr is on 9x */
    KN_SNAP   = 8       /* scan 0x37 by hand; MapVirtualKey gives 0 */
};

struct KeyName
{
    const char *name;
    int vk;
    int flags;
};

/* NAMES, not scan codes, and lower case so the compare is one pass.
 *
 * Aliases are deliberate and cheap: a model that writes `Esc`, `Return`,
 * `PgDn` or `Del` meant the same key, and refusing it teaches nothing. What
 * is NOT here is anything whose absence is better than a guess -- no `Break`,
 * no `SysReq`, nothing that needs a scan code this does not have.
 *
 * Scraped by tests/python/guest/test_guest_agreement.py so the bridge's own
 * list cannot drift from this one. Keep the braces and the quoting plain.
 */
static const KeyName KEY_NAMES[] = {
    { "backspace", VK_BACK },     { "bksp",   VK_BACK },
    { "tab",       VK_TAB },      { "enter",  VK_RETURN },
    { "return",    VK_RETURN },   { "escape", VK_ESCAPE },
    { "esc",       VK_ESCAPE },   { "space",  VK_SPACE },
    { "delete",    VK_DELETE },   { "del",    VK_DELETE },
    { "insert",    VK_INSERT },   { "ins",    VK_INSERT },
    { "home",      VK_HOME },     { "end",    VK_END },
    { "pageup",    VK_PRIOR },    { "pgup",   VK_PRIOR },
    { "pagedown",  VK_NEXT },     { "pgdn",   VK_NEXT },
    { "up",        VK_UP },       { "down",   VK_DOWN },
    { "left",      VK_LEFT },     { "right",  VK_RIGHT },
    { "f1",  VK_F1 },  { "f2",  VK_F2 },  { "f3",  VK_F3 },
    { "f4",  VK_F4 },  { "f5",  VK_F5 },  { "f6",  VK_F6 },
    { "f7",  VK_F7 },  { "f8",  VK_F8 },  { "f9",  VK_F9 },
    { "f10", VK_F10 }, { "f11", VK_F11 }, { "f12", VK_F12 },
    /* KEYS_V1's additions (2026-10-02), for the `input` step list: holding
     * modifiers on their own, the right-hand sides, the keypad and the keys
     * a chord rarely names but a person sometimes needs. */
    { "f13", VK_F13 }, { "f14", VK_F14 }, { "f15", VK_F15 },
    { "f16", VK_F16 }, { "f17", VK_F17 }, { "f18", VK_F18 },
    { "f19", VK_F19 }, { "f20", VK_F20 }, { "f21", VK_F21 },
    { "f22", VK_F22 }, { "f23", VK_F23 }, { "f24", VK_F24 },
    { "shift",  VK_SHIFT, 0 },        { "lshift", VK_SHIFT, 0 },
    { "rshift", VK_SHIFT, KN_RSHIFT },
    { "ctrl",   VK_CONTROL, 0 },      { "control", VK_CONTROL, 0 },
    { "lctrl",  VK_CONTROL, 0 },      { "rctrl", VK_CONTROL, KN_EXT },
    { "alt",    VK_MENU, 0 },         { "lalt",  VK_MENU, 0 },
    { "ralt",   VK_MENU, KN_EXT },    { "altgr", VK_MENU, KN_ALTGR },
    { "lwin",   VK_LWIN, KN_EXT },    { "rwin",  VK_RWIN, KN_EXT },
    { "apps",   VK_APPS, KN_EXT },
    { "capslock", VK_CAPITAL, 0 },    { "numlock", VK_NUMLOCK, KN_EXT },
    { "scrolllock", VK_SCROLL, 0 },
    { "printscreen", VK_SNAPSHOT, KN_SNAP }, { "prtsc", VK_SNAPSHOT, KN_SNAP },
    { "pause",  VK_PAUSE, 0 },
    { "numpad0", VK_NUMPAD0, 0 },     { "numpad1", VK_NUMPAD1, 0 },
    { "numpad2", VK_NUMPAD2, 0 },     { "numpad3", VK_NUMPAD3, 0 },
    { "numpad4", VK_NUMPAD4, 0 },     { "numpad5", VK_NUMPAD5, 0 },
    { "numpad6", VK_NUMPAD6, 0 },     { "numpad7", VK_NUMPAD7, 0 },
    { "numpad8", VK_NUMPAD8, 0 },     { "numpad9", VK_NUMPAD9, 0 },
    { "numpadmult", VK_MULTIPLY, 0 }, { "numpadadd", VK_ADD, 0 },
    { "numpadsub", VK_SUBTRACT, 0 },  { "numpaddot", VK_DECIMAL, 0 },
    { "numpaddiv", VK_DIVIDE, KN_EXT },
    { "numpadenter", VK_RETURN, KN_EXT }
};
enum { KEY_NAMES_N = sizeof(KEY_NAMES) / sizeof(KEY_NAMES[0]) };

static char lowerAscii(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* `a` against a NUL-terminated lower-case name, case-insensitively, for
 * exactly `len` characters of `a`. */
static bool nameIs(const char *a, unsigned len, const char *lower)
{
    unsigned i;
    for (i = 0; i < len; i++)
    {
        if (!lower[i] || lowerAscii(a[i]) != lower[i])
            return false;
    }
    return lower[i] == '\0';
}

/* One `Ctrl+Shift+Name` body, between the brackets. False if the name is not
 * one this knows, in which case nothing is written. */
static bool parseKeyBody(const char *body, unsigned len, int &vk, int &mods)
{
    unsigned at = 0;
    vk = 0;
    mods = 0;

    for (;;)
    {
        /* A `+` SEPARATES A MODIFIER FROM WHAT FOLLOWS, and is also a
         * perfectly good key name on its own -- `[Ctrl++]`. So the split
         * looks for a `+` that is not the last character. */
        unsigned plus = at;
        while (plus < len && body[plus] != '+')
            plus++;
        if (plus >= len || plus + 1 >= len)
            break;                      /* no separator left: the rest is the key */

        unsigned n = plus - at;
        if (nameIs(body + at, n, "ctrl") || nameIs(body + at, n, "control"))
            mods |= KEYMOD_CTRL;
        else if (nameIs(body + at, n, "shift"))
            mods |= KEYMOD_SHIFT;
        else if (nameIs(body + at, n, "alt"))
            mods |= KEYMOD_ALT;
        else
            return false;               /* a word that is not a modifier */
        at = plus + 1;
    }

    unsigned n = len - at;
    if (!n)
        return false;

    for (int i = 0; i < KEY_NAMES_N; i++)
    {
        if (nameIs(body + at, n, KEY_NAMES[i].name))
        {
            vk = KEY_NAMES[i].vk;
            return true;
        }
    }

    /* A SINGLE CHARACTER IS A KEY TOO, which is the whole point of
     * `[Ctrl+A]`. VkKeyScanA so it is the right key on this layout, and its
     * own shift state is folded in -- `[Ctrl+?]` on a US layout is
     * Ctrl+Shift+/ and has to be sent that way. */
    if (n == 1)
    {
        SHORT vs = VkKeyScanA(body[at]);
        if (vs == -1)
            return false;
        vk = vs & 0xFF;
        mods |= (vs >> 8) & 0x07;
        return true;
    }
    return false;
}

/* The token starting at `p` (which points at the opening bracket). Returns the
 * number of characters consumed, or 0 if this is not a token this understands
 * -- including an unterminated bracket, which is refused rather than typed. */
static unsigned parseKeyToken(const char *p, int &vk, int &mods)
{
    char close = (*p == '[') ? ']' : '}';
    unsigned len = 0;
    while (p[1 + len] && p[1 + len] != close)
        len++;
    if (p[1 + len] != close || !len)
        return 0;
    if (!parseKeyBody(p + 1, len, vk, mods))
        return 0;
    return len + 2;
}

/* Typing keeps THIS thread's queue moving.
 *
 * The step runner's thread holds out-of-context WinEvent hooks (UiWatch),
 * and on Windows 98 each event they catch is queued to this thread to be
 * called back. Typing into an Edit raises several per keystroke. Nothing
 * pumped while a long string was sent, and past about 220-250 characters
 * delivery STOPPED: the rest of the string and every key after it were
 * dropped, while every keybd_event "succeeded" and the step said all of
 * them were sent (measured on the Athlon, 2026-10-03, into Notepad and into
 * Gaston's own input box). It was not the rate -- typing at half speed
 * stopped at the same place -- and the same string cut into 50-character
 * steps with a `wait` between them, which pumps, arrived whole.
 *
 * So every PUMP_EVERY events the queue is drained exactly as UiWatch's own
 * drainQueue does it, WM_QUIT put back so a shutdown is not eaten. */
#define PUMP_EVERY 16

static bool pumpOwnQueue()
{
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
    {
        if (msg.message == WM_QUIT)
        {
            PostQuitMessage((int)msg.wParam);
            return true;
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return false;
}

/* False when the application is quitting: stop typing. */
static bool pace(unsigned &events, unsigned add)
{
    unsigned before = events;
    events += add;
    if (before / PUMP_EVERY != events / PUMP_EVERY)
        return !pumpOwnQueue();
    return true;
}

static unsigned eventsFor(int mods)
{
    unsigned n = 2;
    if (mods & KEYMOD_SHIFT) n += 2;
    if (mods & KEYMOD_CTRL)  n += 2;
    if (mods & KEYMOD_ALT)   n += 2;
    return n;
}

InputResult Input::typeText(HWND target, const char *text,
                            char *badKey, unsigned badKeySize,
                            unsigned *sent)
{
    unsigned keys = 0;
    if (sent)
        *sent = 0;
    if (badKey && badKeySize)
        badKey[0] = '\0';
    if (!text)
        return INPUT_FAILED;

    /* PASS ONE: VALIDATE THE WHOLE STRING, before a single keystroke.
     *
     * A string half delivered into somebody's text box is worse than one
     * refused -- and worse than that, the caller cannot tell how far it got.
     * So an unknown `[Name]` is found here, with nothing typed and the token
     * named back. */
    for (const char *p = text; *p; )
    {
        if (*p == '[' && p[1] == '[')      { p += 2; continue; }
        if (*p == '{' && p[1] == '{')      { p += 2; continue; }
        if (*p == '[' || *p == '{')
        {
            int vk = 0, mods = 0;
            unsigned used = parseKeyToken(p, vk, mods);
            if (!used)
            {
                if (badKey && badKeySize)
                {
                    /* Up to the closing bracket, or the end: enough for the
                     * caller to quote back exactly what it did not like. */
                    unsigned n = 0;
                    char close = (*p == '[') ? ']' : '}';
                    while (p[n] && n + 1 < badKeySize)
                    {
                        badKey[n] = p[n];
                        if (p[n] == close) { n++; break; }
                        n++;
                    }
                    badKey[n] = '\0';
                }
                return INPUT_BAD_KEY;
            }
            p += used;
            continue;
        }
        p++;
    }

    InputResult r = focus(target);
    if (r != INPUT_OK)
        return r;

    /* PASS TWO: send it. */
    unsigned events = 0;
    for (const char *p = text; *p; )
    {
        int vk, mods;
        unsigned used;

        if ((*p == '[' && p[1] == '[') || (*p == '{' && p[1] == '{'))
        {
            vk = VkKeyScanA(*p) & 0xFF;
            mods = (VkKeyScanA(*p) >> 8) & 0x07;
            used = 2;
        }
        else if (*p == '[' || *p == '{')
        {
            used = parseKeyToken(p, vk, mods);
            /* Pass one proved this parses; a zero here would be a different
             * string, which cannot happen. */
            if (!used)
                return INPUT_FAILED;
        }
        else
        {
            /* VkKeyScan gives the virtual key in the low byte and the shift
             * state in the high one, for the CURRENT keyboard layout -- which
             * is why this is not a lookup table: the same character is a
             * different key on a German keyboard. */
            SHORT vs = VkKeyScanA(*p);
            if (vs == -1)
            {
                p++;
                continue;              /* not typeable on this layout */
            }
            vk = vs & 0xFF;
            mods = (vs >> 8) & 0x07;
            used = 1;
        }

        /* NEVER, on any path, and checked on the composed modifiers rather
         * than on the keyboard state: `[Ctrl+Alt+Delete]` reaches here as one
         * token and would otherwise sail past pressKey's guard, which only
         * sees keys already held down. On 9x the VMM owns this at ring 0 so
         * it probably cannot be synthesised at all -- but the cost of being
         * wrong is somebody's machine restarting. */
        if (vk == VK_DELETE && (mods & KEYMOD_CTRL) && (mods & KEYMOD_ALT))
            return INPUT_FAILED;

        if (mods & KEYMOD_SHIFT) keybd_event(VK_SHIFT, 0, 0, 0);
        if (mods & KEYMOD_CTRL)  keybd_event(VK_CONTROL, 0, 0, 0);
        if (mods & KEYMOD_ALT)   keybd_event(VK_MENU, 0, 0, 0);
        tapVk(vk, isExtendedVk(vk));
        if (mods & KEYMOD_ALT)   keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
        if (mods & KEYMOD_CTRL)  keybd_event(VK_CONTROL, 0, KEYEVENTF_KEYUP, 0);
        if (mods & KEYMOD_SHIFT) keybd_event(VK_SHIFT, 0, KEYEVENTF_KEYUP, 0);

        /* Re-check every character. A dialog can close under us halfway
         * through a string, and the rest would go to whatever inherited the
         * foreground -- which is exactly how a DELTREE ended up half in a
         * DOS box and half in a chat input on this project's own VM. */
        keys++;
        if (sent)
            *sent = keys;
        if (GetForegroundWindow() != rootOf(target))
            return INPUT_NOT_FOREGROUND;
        if (!pace(events, eventsFor(mods)))
            return INPUT_FAILED;
        p += used;
    }
    return INPUT_OK;
}

/* ---- the `input` step list's primitives -------------------------------- */

static bool nameIsAnyCase(const char *a, const char *lower)
{
    unsigned i;
    for (i = 0; a[i]; i++)
        if (!lower[i] || lowerAscii(a[i]) != lower[i])
            return false;
    return lower[i] == '\0';
}

bool Input::keyByName(const char *name, KeySpec &out)
{
    if (!name || !*name)
        return false;
    for (int i = 0; i < KEY_NAMES_N; i++)
    {
        if (!nameIsAnyCase(name, KEY_NAMES[i].name))
            continue;
        int vk = KEY_NAMES[i].vk, fl = KEY_NAMES[i].flags;
        out.vk = (BYTE)vk;
        out.scan = (BYTE)((fl & KN_RSHIFT) ? 0x36 : (fl & KN_SNAP) ? 0x37 : 0);
        out.extended = (fl & KN_EXT) != 0 || isExtendedVk(vk);
        out.altGr = (fl & KN_ALTGR) != 0;
        return true;
    }
    return false;
}

static void markBit(BYTE *bits, int vk, bool on)
{
    if (on) bits[vk >> 3] |= (BYTE)(1u << (vk & 7));
    else    bits[vk >> 3] &= (BYTE)~(1u << (vk & 7));
}

static bool testBit(const BYTE *bits, int vk)
{
    return (bits[vk >> 3] & (1u << (vk & 7))) != 0;
}

void Input::sendKey(const KeySpec &k, bool up)
{
    UINT scan = k.scan ? k.scan : MapVirtualKeyA(k.vk, 0);
    DWORD flags = (k.extended ? KEYEVENTF_EXTENDEDKEY : 0)
                | (up ? KEYEVENTF_KEYUP : 0);
    keybd_event(k.vk, (BYTE)scan, flags, 0);
    markBit(m_held, k.vk, !up);
    markBit(m_heldExt, k.vk, !up && k.extended);
}

int Input::heldMods() const
{
    int m = 0;
    if (testBit(m_held, VK_CONTROL) || (GetAsyncKeyState(VK_CONTROL) & 0x8000))
        m |= KEYMOD_CTRL;
    if (testBit(m_held, VK_MENU) || (GetAsyncKeyState(VK_MENU) & 0x8000))
        m |= KEYMOD_ALT;
    if (testBit(m_held, VK_SHIFT) || (GetAsyncKeyState(VK_SHIFT) & 0x8000))
        m |= KEYMOD_SHIFT;
    return m;
}

bool Input::ctrlAltHeld() const
{
    const int both = KEYMOD_CTRL | KEYMOD_ALT;
    return (heldMods() & both) == both;
}

/* The driving indicator's cancel chord, refused to everything synthesised.
 *
 * A real key and a keybd_event are indistinguishable to RegisterHotKey, so
 * a list that typed this would press the person's own Stop. BOTH programs'
 * chords are refused by BOTH programs: either may be the one that got the
 * registration (first come), and a step list has no way to know which.
 *
 * KEYMOD_ and not MOD_: winuser.h's MOD_ALT is 1 and this file's
 * KEYMOD_ALT is 4 -- see the enum above, which Watcom caught as a syntax
 * error and which would otherwise have been silently wrong. */
bool Input::isCancelChord(UINT vk, int mods)
{
    const int all = KEYMOD_CTRL | KEYMOD_ALT | KEYMOD_SHIFT;
    if (vk != RC_CHORD_VK_CLIENT && vk != RC_CHORD_VK_REMOTE)
        return false;
    return (mods & all) == all;
}

InputResult Input::keyDown(const KeySpec &k)
{
    /* The same refusal as typeText's, on held state this time: Ctrl and Alt
     * may have gone down in two earlier steps. */
    if (k.vk == VK_DELETE && ctrlAltHeld())
        return INPUT_FAILED;
    /* And the cancel chord, by the same route -- four separate keydowns
     * are a chord too. */
    if (isCancelChord(k.vk, heldMods()))
        return INPUT_REFUSED_CHORD;
    if (k.altGr)
    {
        KeySpec ctrl = { VK_CONTROL, 0, false, false };
        KeySpec ralt = { VK_MENU, 0, true, false };
        sendKey(ctrl, false);
        sendKey(ralt, false);
        return INPUT_OK;
    }
    sendKey(k, false);
    return INPUT_OK;
}

InputResult Input::keyUp(const KeySpec &k)
{
    if (k.altGr)
    {
        KeySpec ctrl = { VK_CONTROL, 0, false, false };
        KeySpec ralt = { VK_MENU, 0, true, false };
        sendKey(ralt, true);
        sendKey(ctrl, true);
        return INPUT_OK;
    }
    sendKey(k, true);
    return INPUT_OK;
}

static const KeySpec SPEC_SHIFT = { VK_SHIFT, 0, false, false };
static const KeySpec SPEC_CTRL  = { VK_CONTROL, 0, false, false };
static const KeySpec SPEC_ALT   = { VK_MENU, 0, false, false };

InputResult Input::tapKey(const KeySpec &k, int mods)
{
    if (k.vk == VK_DELETE
        && (((mods & KEYMOD_CTRL) && (mods & KEYMOD_ALT)) || ctrlAltHeld()))
        return INPUT_FAILED;
    /* THE ONE ROUTE THAT CAN ACTUALLY TYPE THE CHORD, and the reason the
     * refusal is here rather than only in keyDown: `tap key=f12 mods=7`
     * arrives as one step, and tapKey DISCARDS keyDown's return -- a guard
     * there alone would refuse the keystroke and report `ok`, which is the
     * silent lie INPUT_BAD_KEY was introduced to kill. Composed modifiers
     * OR held ones, like the VK_DELETE line above it. */
    if (isCancelChord(k.vk, mods | heldMods()))
        return INPUT_REFUSED_CHORD;
    if (mods & KEYMOD_CTRL)  sendKey(SPEC_CTRL, false);
    if (mods & KEYMOD_ALT)   sendKey(SPEC_ALT, false);
    if (mods & KEYMOD_SHIFT) sendKey(SPEC_SHIFT, false);
    keyDown(k);
    keyUp(k);
    if (mods & KEYMOD_SHIFT) sendKey(SPEC_SHIFT, true);
    if (mods & KEYMOD_ALT)   sendKey(SPEC_ALT, true);
    if (mods & KEYMOD_CTRL)  sendKey(SPEC_CTRL, true);
    return INPUT_OK;
}

InputResult Input::tapChar(unsigned char c, int mods, HKL hkl)
{
    KeySpec k = { 0, 0, false, false };
    if (c >= 'a' && c <= 'z')
        k.vk = (BYTE)(c - 'a' + 'A');
    else if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
        k.vk = c;
    else
    {
        SHORT vs = VkKeyScanExA((CHAR)c, hkl);
        if (vs == -1 || ((vs >> 8) & ~0x07))
            return INPUT_BAD_KEY;
        k.vk = (BYTE)(vs & 0xFF);
        mods |= (vs >> 8) & 0x07;
    }
    return tapKey(k, mods);
}

/* What ToAsciiEx produces for `vk` with modifier bits held, on `hkl`, with
 * this thread's keyboard state otherwise empty. A dead key returns < 0 and
 * LEAVES ITSELF PENDING in this thread -- the caller flushes. */
static int asciiFor(HKL hkl, UINT vk, int mods, unsigned char &out)
{
    BYTE ks[256];
    WORD buf[2] = { 0, 0 };
    memset(ks, 0, sizeof(ks));
    if (mods & KEYMOD_SHIFT) ks[VK_SHIFT] = 0x80;
    if (mods & KEYMOD_CTRL)  ks[VK_CONTROL] = 0x80;
    if (mods & KEYMOD_ALT)   ks[VK_MENU] = 0x80;
    int r = ToAsciiEx(vk, MapVirtualKeyExA(vk, 0, hkl), ks, buf, 0, hkl);
    out = (unsigned char)(buf[0] & 0xFF);
    return r;
}

enum CharWay { CW_KEY, CW_DEAD, CW_ALTNUM, CW_ENTER, CW_TAB, CW_SKIP,
               CW_NONE };

/* How to produce one character on `hkl`. Measured, not assumed
 * (research/measurements/keyboard-layouts-vm-20261002.txt): VkKeyScanEx can
 * name a key that produces NOTHING -- EURO on US is "Ctrl+2" -- so a key is
 * trusted only when ToAsciiEx agrees. A dead key is pressed then followed
 * by Space, which yields the bare accent. Everything else printable goes by
 * Alt+Numpad 0nnn, which delivered every test character on every layout. */
static CharWay planChar(const unsigned char *p, unsigned left, HKL hkl,
                        int &vk, int &mods)
{
    unsigned char c = p[0];
    vk = 0;
    mods = 0;
    if (c == '\r')
        return (left > 1 && p[1] == '\n') ? CW_SKIP : CW_ENTER;
    if (c == '\n')
        return CW_ENTER;
    if (c == '\t')
        return CW_TAB;
    if (c < 0x20 || c == 0x7F)
        return CW_NONE;

    SHORT vs = VkKeyScanExA((CHAR)c, hkl);
    if (vs != -1 && !((vs >> 8) & ~0x07))
    {
        unsigned char got = 0, flushed = 0;
        vk = vs & 0xFF;
        mods = (vs >> 8) & 0x07;
        int r = asciiFor(hkl, (UINT)vk, mods, got);
        if (r == 1 && got == c)
            return CW_KEY;
        if (r < 0)
        {
            /* The flush, which the measurement showed is what keeps the
             * NEXT character from combining with this one. */
            asciiFor(hkl, VK_SPACE, 0, flushed);
            if (flushed == c)
                return CW_DEAD;
        }
    }
    vk = 0;
    mods = 0;
    return CW_ALTNUM;
}

void Input::altNumpad(unsigned char c)
{
    char digits[8];
    rc_strf(digits, sizeof(digits), "0%u", (unsigned)c);
    sendKey(SPEC_ALT, false);
    for (const char *d = digits; *d; d++)
    {
        KeySpec n = { (BYTE)(VK_NUMPAD0 + (*d - '0')), 0, false, false };
        sendKey(n, false);
        sendKey(n, true);
    }
    sendKey(SPEC_ALT, true);
}

/* The foreground is still where the caller is typing: the root of the
 * expected window, or a window it owns (its own dialog). */
static bool stillThere(HWND expectTop)
{
    if (!expectTop)
        return true;
    HWND fg = GetForegroundWindow();
    for (HWND h = Input::rootOf(fg); h; h = GetWindow(h, GW_OWNER))
        if (h == expectTop)
            return true;
    return false;
}

InputResult Input::typeChars(const char *text, unsigned len, HKL hkl,
                             HWND expectTop, unsigned &sent, unsigned &badAt)
{
    const unsigned char *t = (const unsigned char *)text;
    int vk, mods;
    sent = 0;
    badAt = 0;

    /* PASS ONE: every character has a way, before the first is sent. */
    for (unsigned i = 0; i < len; i++)
    {
        if (planChar(t + i, len - i, hkl, vk, mods) == CW_NONE)
        {
            badAt = i;
            return INPUT_BAD_CHAR;
        }
    }

    unsigned events = 0;
    for (unsigned i = 0; i < len; i++)
    {
        if (!stillThere(expectTop))
            return INPUT_FOCUS_LOST;
        switch (planChar(t + i, len - i, hkl, vk, mods))
        {
        case CW_KEY:
        {
            KeySpec k = { (BYTE)vk, 0, isExtendedVk(vk), false };
            tapKey(k, mods);
            if (!pace(events, eventsFor(mods)))
                return INPUT_FAILED;
            break;
        }
        case CW_DEAD:
        {
            KeySpec k = { (BYTE)vk, 0, false, false };
            KeySpec space = { VK_SPACE, 0, false, false };
            tapKey(k, mods);
            tapKey(space, 0);
            if (!pace(events, eventsFor(mods) + 2))
                return INPUT_FAILED;
            break;
        }
        case CW_ALTNUM:
            altNumpad(t[i]);
            if (!pace(events, 10))      /* Alt, four numpad taps, Alt */
                return INPUT_FAILED;
            break;
        case CW_ENTER:
        {
            KeySpec k = { VK_RETURN, 0, false, false };
            tapKey(k, 0);
            if (!pace(events, 2))
                return INPUT_FAILED;
            break;
        }
        case CW_TAB:
        {
            KeySpec k = { VK_TAB, 0, false, false };
            tapKey(k, 0);
            if (!pace(events, 2))
                return INPUT_FAILED;
            break;
        }
        case CW_SKIP:
            continue;
        case CW_NONE:
            return INPUT_BAD_CHAR;      /* pass one ruled this out */
        }
        sent++;
    }
    return INPUT_OK;
}

static DWORD buttonFlag(MouseButton b, bool up)
{
    switch (b)
    {
    case BTN_RIGHT:  return up ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_RIGHTDOWN;
    case BTN_MIDDLE: return up ? MOUSEEVENTF_MIDDLEUP : MOUSEEVENTF_MIDDLEDOWN;
    default:         return up ? MOUSEEVENTF_LEFTUP : MOUSEEVENTF_LEFTDOWN;
    }
}

static void moveAbsolute(int x, int y)
{
    int cx = GetSystemMetrics(SM_CXSCREEN), cy = GetSystemMetrics(SM_CYSCREEN);
    if (cx < 2) cx = 2;
    if (cy < 2) cy = 2;
    /* MOUSEEVENTF_ABSOLUTE so the window under the cursor gets WM_MOUSEMOVE
     * the way a hand would make it -- a drag is a stream of those -- and
     * SetCursorPos after, because the 0..65535 scale rounds. */
    mouse_event(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE,
                (DWORD)((x * 65535L) / (cx - 1)),
                (DWORD)((y * 65535L) / (cy - 1)), 0, 0);
    SetCursorPos(x, y);
}

void Input::moveTo(int x, int y)
{
    if (!m_heldButtons)
    {
        moveAbsolute(x, y);
        return;
    }
    POINT from;
    GetCursorPos(&from);
    int dx = x - from.x, dy = y - from.y;
    int dist = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy)
             ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
    int steps = dist / 8;
    if (steps < 1) steps = 1;
    if (steps > 24) steps = 24;
    for (int i = 1; i <= steps; i++)
    {
        moveAbsolute(from.x + dx * i / steps, from.y + dy * i / steps);
        Sleep(10);
    }
}

InputResult Input::buttonDown(MouseButton b)
{
    POINT p;
    GetCursorPos(&p);
    if (isOurs(WindowFromPoint(p)))
        return INPUT_REFUSED_SELF;
    mouse_event(buttonFlag(b, false), 0, 0, 0, 0);
    m_heldButtons |= 1 << b;
    return INPUT_OK;
}

InputResult Input::buttonUp(MouseButton b)
{
    mouse_event(buttonFlag(b, true), 0, 0, 0, 0);
    m_heldButtons &= ~(1 << b);
    return INPUT_OK;
}

InputResult Input::clickButtonAt(HWND expect, int x, int y, MouseButton b,
                                 int count)
{
    POINT p;
    p.x = x; p.y = y;
    if (!expect)
    {
        /* No window named: nothing to be occluded from, but never one of
         * ours, whatever the point. */
        moveAbsolute(x, y);
        if (isOurs(WindowFromPoint(p)))
            return INPUT_REFUSED_SELF;
    }
    else
    {
        /* clickAt's raise-and-check, without its own click. */
        InputResult r = clickAt(expect, x, y, true);
        if (r != INPUT_OK)
            return r;
        moveAbsolute(x, y);
    }
    for (int i = 0; i < count; i++)
    {
        mouse_event(buttonFlag(b, false), 0, 0, 0, 0);
        mouse_event(buttonFlag(b, true), 0, 0, 0, 0);
    }
    return INPUT_OK;
}

InputResult Input::closeWindow(HWND top)
{
    if (!top || !IsWindow(top))
        return INPUT_NO_WINDOW;
    if (isOurs(top))
        return INPUT_REFUSED_SELF;
    return PostMessageA(top, WM_CLOSE, 0, 0) ? INPUT_OK : INPUT_FAILED;
}

bool Input::anyHeld() const
{
    if (m_heldButtons)
        return true;
    for (int i = 0; i < 32; i++)
        if (m_held[i])
            return true;
    return false;
}

void Input::releaseAll()
{
    for (int b = BTN_LEFT; b <= BTN_MIDDLE; b++)
        if (m_heldButtons & (1 << b))
            buttonUp((MouseButton)b);
    /* Ordinary keys first, the modifiers last: releasing Ctrl before the
     * letter it was held for would turn a stuck Ctrl+S into a typed "s". */
    for (int pass = 0; pass < 2; pass++)
    {
        for (int vk = 1; vk < 256; vk++)
        {
            if (!testBit(m_held, vk))
                continue;
            bool mod = vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU;
            if ((pass == 0) == mod)
                continue;
            KeySpec k = { (BYTE)vk, 0, testBit(m_heldExt, vk) != 0, false };
            sendKey(k, true);
        }
    }
}

/* ---- the clipboard ------------------------------------------------------ */

/* How hard to try for a clipboard another process is holding. The owner is
 * usually a program painting a menu or finishing a copy, which is over in
 * milliseconds; a program that holds it for a second is broken and waiting
 * longer does not fix it. Five tries over ~100ms, then the honest refusal. */
enum { CLIP_TRIES = 5, CLIP_WAIT_MS = 20 };

static bool clipOpen(void)
{
    for (int i = 0; i < CLIP_TRIES; i++)
    {
        if (OpenClipboard(NULL))
            return true;
        Sleep(CLIP_WAIT_MS);
    }
    return false;
}

ClipResult rc_clip_read(char *out, unsigned cap, unsigned &len,
                        unsigned &total)
{
    len = 0;
    total = 0;
    if (!out || !cap)
        return CLIP_FAILED;
    out[0] = '\0';

    /* Asked BEFORE opening, because IsClipboardFormatAvailable does not need
     * the clipboard open and the answer is what decides whether opening it --
     * which locks every other program out of it -- is worth doing at all. */
    if (!IsClipboardFormatAvailable(CF_TEXT))
        return CLIP_NO_TEXT;
    if (!clipOpen())
        return CLIP_BUSY;

    ClipResult r = CLIP_FAILED;
    HANDLE h = GetClipboardData(CF_TEXT);
    if (h)
    {
        const char *p = (const char *)GlobalLock(h);
        if (p)
        {
            /* GlobalSize rounds up to the allocation granularity, so the NUL
             * is what says where the text ends -- not the handle's size. */
            unsigned have = (unsigned)GlobalSize(h);
            unsigned n = 0;
            while (n < have && p[n] != '\0')
                n++;
            total = n;
            len = n < cap - 1 ? n : cap - 1;
            if (len)
                memcpy(out, p, len);
            out[len] = '\0';
            GlobalUnlock(h);
            r = CLIP_OK;
        }
    }
    else
    {
        /* Available and then not readable: the owner is a delayed-render
         * program that failed to produce it. Nothing to report but the fact. */
        r = CLIP_NO_TEXT;
    }
    CloseClipboard();
    return r;
}

ClipResult rc_clip_write(const char *text, unsigned len)
{
    if (!text)
        return CLIP_FAILED;
    if (!clipOpen())
        return CLIP_BUSY;

    ClipResult r = CLIP_FAILED;
    /* EmptyClipboard first, and it is also what takes ownership: without it
     * SetClipboardData belongs to whoever owned the clipboard before. */
    if (EmptyClipboard())
    {
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, len + 1);
        if (h)
        {
            char *p = (char *)GlobalLock(h);
            if (p)
            {
                if (len)
                    memcpy(p, text, len);
                p[len] = '\0';
                GlobalUnlock(h);
                /* ON SUCCESS THE SYSTEM OWNS THE HANDLE and freeing it here
                 * would hand every later paste freed memory. Only the
                 * failure path frees. */
                if (SetClipboardData(CF_TEXT, h))
                    r = CLIP_OK;
                else
                    GlobalFree(h);
            }
            else
                GlobalFree(h);
        }
    }
    CloseClipboard();
    return r;
}

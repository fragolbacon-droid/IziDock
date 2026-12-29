/*
 * IziDock - a lightweight native replacement for RoundedTB's main features.
 *
 * Rounds the Windows 11 taskbar (or splits it into separate rounded
 * segments: Widgets / Apps / Tray) by giving the taskbar window a region
 * with SetWindowRgn. Segment positions come from UI Automation.
 *
 * Build (w64devkit):  sh build.sh
 */

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WINVER       0x0A00
#define _WIN32_WINNT 0x0A00
#define COBJMACROS

#include <windows.h>
#include <shellapi.h>
#include <mmsystem.h>
#include <commctrl.h>
#include <commdlg.h>
#include <oleauto.h>
#include <uiautomation.h>
#include <stdio.h>
#include <math.h>
#include <stdarg.h>
#include <string.h>
#include <wchar.h>

#ifndef UIA_BoundingRectanglePropertyId
#define UIA_BoundingRectanglePropertyId 30001
#endif
#ifndef UIA_ControlTypePropertyId
#define UIA_ControlTypePropertyId 30003
#endif
#ifndef UIA_AutomationIdPropertyId
#define UIA_AutomationIdPropertyId 30011
#endif
#ifndef UIA_ClassNamePropertyId
#define UIA_ClassNamePropertyId 30012
#endif

/* Own GUID definitions so we don't depend on libuuid exporting them. */
static const CLSID TD_CLSID_CUIAutomation =
    {0xff48dba4, 0x60ef, 0x4201, {0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}};
static const IID TD_IID_IUIAutomation =
    {0x30cbe57d, 0xd9d0, 0x452a, {0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}};

/* ------------------------------------------------------------------ */
/* Constants                                                            */
/* ------------------------------------------------------------------ */

#define APP_NAME        L"IziDock"
#define MSG_CLASS       L"IziDock.Msg"
#define SETTINGS_CLASS  L"IziDock.Settings"
#define MUTEX_NAME      L"Local\\IziDock.SingleInstance"

#define WM_APP_TRAY          (WM_APP + 1)
#define WM_APP_SHOWSETTINGS  (WM_APP + 2)
#define WM_APP_WINSHOWN      (WM_APP + 3)
#define WM_APP_WINHIDDEN     (WM_APP + 4)
#define WM_APP_TBCHANGED     (WM_APP + 5)

#define TIMER_TICK      1   /* hover / maximise / Alt+Tab checks */
#define TIMER_LAYOUT    2   /* UI Automation scan of segment positions */
#define TIMER_TAP       3   /* waiting for Explorer to load the transparency helper */
#define TICK_MS         100
#define LAYOUT_MS       1000
#define HOVER_LINGER_MS 600 /* keep hover segments visible briefly after leaving */
#define FAST_TICK_MS    10  /* tick rate while the cursor is near a taskbar or animating */
#define ANIM_MS         150 /* sink duration of hover segments (they appear instantly) */
#define FULL_ANIM_MS    300 /* dock <-> full taskbar (maximised window, Alt+Tab, pause) */
#define NEAR_PX         80  /* "near the taskbar" distance, in pixels at 96 DPI */
#define FAST_LAYOUT_MS  20  /* re-measure rate right after an app opens/closes */
#define STABLE_MS       150 /* a new position must hold still this long to be adopted */
#define GLIDE_MS        180 /* glide duration from old to new segment size */
#define TRACK_MS        35  /* short linear glide between live measurements */

#define GL_NONE  0          /* jump */
#define GL_EASE  1          /* GLIDE_MS ease-out glide */
#define GL_TRACK 2          /* TRACK_MS linear glide: smooths live following */
#define GL_MODEL 3          /* replay of Windows' icon slide (S-curve over MODEL_MS) */
#define GL_INTRO 4          /* INTRO_MS ease-in-out: first shaping, from the full taskbar */
#define INTRO_MS 450

/* Windows' icon slide, fitted from ~100 logged opens/closes: a cubic-bezier
   curve (x1, 0, x2, 1), its duration, and its delay after the event. */
#define OPEN_X1         0.55f
#define OPEN_X2         0.05f
#define OPEN_MS         305
#define OPEN_DELAY_MS   20
#define CLOSE_X1        0.40f
#define CLOSE_X2        0.00f
#define CLOSE_MS        305
#define CLOSE_DELAY_MS  472
#define MODEL_MS        305 /* longest slide, for bookkeeping */
#define SYNC_MAX_MS     30  /* largest timing correction from one measurement */
#define MODEL_LAYOUT_MS 60  /* measure less often while replaying, so frames get drawn */
#define MEASURE_LAG_MS  8   /* a measurement reflects the icons ~half a scan earlier */
#define FOLLOW_MS       700 /* after an app opens, track the growing icon row live */
#define MAX_UNSETTLED_MS 2000 /* safety net: adopt a new width that never holds still */
#define CLOSE_ARM_MS    500 /* after an app closes, the next new Apps size is the final one */
#define CLOSE_LOCK_MS   1100 /* ...and Windows' icon bounce that follows is ignored this long */
#define BURST_MS        1500 /* how long to keep re-measuring fast after such an event */

#define SEG_WIDGETS 0
#define SEG_APPS    1
#define SEG_TRAY    2
#define SEG_COUNT   3

#define VIS_ALWAYS  0
#define VIS_HOVER   1
#define VIS_HIDDEN  2

#define AH_LEAVE    0
#define AH_SHOW     1
#define AH_HIDE     2

#define MAX_TB 8

/* Menu / control IDs */
#define ID_MENU_SETTINGS 1001
#define ID_MENU_PAUSE    1002
#define ID_MENU_EXIT     1003

#define IDC_SEG0      101
#define IDC_SEG1      102
#define IDC_SEG2      103
#define IDC_VIS       110
#define IDC_RADIUS    111
#define IDC_TOP       112
#define IDC_BOTTOM    113
#define IDC_LEFT      114
#define IDC_RIGHT     115
#define IDC_WIDTH     116
#define IDC_SEGDESC   117
#define IDC_SPLIT     120
#define IDC_RESTMAX   121
#define IDC_RESTALT   122
#define IDC_COMPAT    123
#define IDC_AUTOHIDE  124
#define IDC_TRAYICON  125
#define IDC_STARTUP   126
#define IDC_ANIMFULL  127
#define IDC_LOOK      128
#define IDC_BLUR      129
#define IDC_BLURVAL   132
#define IDC_TINTSWATCH 133
#define IDC_TINTPICK  134
#define IDC_TINT      135
#define IDC_TINTVAL   136
#define IDC_APPLY     130
#define IDC_CLOSE     131

/* ------------------------------------------------------------------ */
/* Settings                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    int vis;      /* VIS_* */
    int radius;
    int top, bottom, left, right;
    int width;    /* 0 = automatic */
} SegSettings;

typedef struct {
    SegSettings seg[SEG_COUNT];
    int split;          /* split taskbar into segments (dock mode) */
    int restoreMax;     /* full taskbar while a maximised window is active */
    int restoreAltTab;  /* full taskbar while Alt+Tab / Win+Tab is open */
    int compat;         /* re-apply shape regularly (TranslucentTB etc.) */
    int animFull;       /* animate dock <-> full taskbar (shrink-in, maximise...) */
    int autohide;       /* AH_* */
    int trayIcon;       /* 0 = show, 1 = hide */
    int look;           /* built-in transparency on (instead of TranslucentTB) */
    int blur;           /* 100 = full blur, 0 = fully clear */
    int tintRgb;        /* tint colour, 0x00RRGGBB */
    int tint;           /* tint strength 0..100 */
} Settings;

static const wchar_t *SEG_NAMES[SEG_COUNT] = { L"Widgets", L"Apps", L"Tray" };  /* INI sections */

/* What the settings window shows for each segment. */
static const wchar_t *SEG_LABELS[SEG_COUNT] = { L"Widgets (left)", L"Apps (centre)", L"Tray (right)" };
static const wchar_t *SEG_DESCS[SEG_COUNT] = {
    L"The Widgets button at the far left of the taskbar (weather and news). "
    L"Only appears if Widgets is turned on in Windows.",
    L"Start, Search, Task View and your pinned and running app icons in the middle. "
    L"This is the dock itself.",
    L"The system tray on the right: hidden-icons arrow, tray icons, network, volume, "
    L"battery, clock and notifications."
};

/* ------------------------------------------------------------------ */
/* Per-taskbar state                                                    */
/* ------------------------------------------------------------------ */

typedef struct {
    HWND  hwnd;
    RECT  seg[SEG_COUNT];   /* screen coordinates */
    BOOL  has[SEG_COUNT];
    BOOL  layoutOk;
    DWORD hoverUntil[SEG_COUNT];   /* per segment: visible-on-hover until this tick */
    float prog[SEG_COUNT];         /* reveal animation progress 0..1 */
    float fullProg;                /* 0 = dock, 1 = full taskbar, in between = morphing */
    float fullFrom;                /* fullProg when the current switch started */
    float fullTarget;              /* where the current switch is heading */
    DWORD fullStart;               /* when it started */
    HWND  lastMaxWnd;              /* the maximised window that made it full */
    BOOL  lastFullWant;            /* last full/dock decision (for the log) */
    DWORD lastAnimTick;
    /* a measured layout waits here until it is confirmed by a second scan */
    /* Per segment, so one segment's movement never delays another. */
    RECT  pend[SEG_COUNT];
    BOOL  pendHas[SEG_COUNT];
    BOOL  pending[SEG_COUNT];
    DWORD pendSince[SEG_COUNT];    /* when the pending value last changed */
    DWORD pendFirst[SEG_COUNT];    /* when the segment first started to differ */
    /* glide from the previous position to the newly adopted one */
    RECT  from[SEG_COUNT];
    DWORD glideStart[SEG_COUNT];
    BOOL  gliding[SEG_COUNT];
    int   glideMode[SEG_COUNT];    /* GL_EASE or GL_TRACK */
    DWORD closeArmUntil;           /* an app closed: take the next new Apps size at once */
    DWORD appsLockUntil;           /* then ride out Windows' icon bounce until this tick */
    RECT  lockFinal;               /* the final Apps size taken at close */
    LONG  holdLeft;                /* left edge held where the icons still are */
    BOOL  holdingLeft;             /* waiting for Windows to start sliding the icons */
    BOOL  sawSwing;                /* the slide has started */
    LONG  trackPrev;               /* previous measured left edge while following */
    RECT  openBase;                /* Apps size when the latest app opened */
    BOOL  model;                   /* replaying Windows' slide on the left edge */
    BOOL  modelSynced;
    BOOL  modelUsed;               /* one replay per open/close */
    LONG  modelS, modelF;          /* left edge: slide start and end */
    DWORD eventTick;               /* when the latest app opened/closed */
    float modelX1, modelX2;        /* curve of the slide being replayed */
    DWORD modelDur;
    BOOL  trackValid;
    RECT  lastMeas[SEG_COUNT];     /* for the diagnostic log */
    BOOL  lastMeasHas[SEG_COUNT];
    /* last applied shape, to avoid needless SetWindowRgn calls */
    BOOL  applied;
    BOOL  lastFull;
    int   lastN, lastW, lastH;
    RECT  lastR[SEG_COUNT];
    int   lastRad[SEG_COUNT];
} Taskbar;

/* ------------------------------------------------------------------ */
/* Globals                                                              */
/* ------------------------------------------------------------------ */

static HINSTANCE g_hInst;
static HWND      g_hMsg;
static HWND      g_hSettings;
static UINT      g_msgTaskbarCreated;
static BOOL      g_paused;
static BOOL      g_trayShown;
static wchar_t   g_iniPath[MAX_PATH];

static Settings  g_set;     /* active settings */
static Settings  g_edit;    /* working copy in the settings window */
static int       g_curSeg = SEG_APPS;

static Taskbar   g_tb[MAX_TB];
static int       g_ntb;

static BOOL      g_animating;   /* some segment is mid-animation */
static BOOL      g_near;        /* cursor is near some taskbar */
static UINT      g_tickMs = TICK_MS;
static UINT      g_layoutMs = LAYOUT_MS;
static BOOL      g_hiRes;           /* 1 ms timer resolution active */
static void UpdateTimerRes(void);
static DWORD     g_burstUntil;      /* fast re-measuring until this tick */
static DWORD     g_followUntil;     /* an app just opened: follow Apps growth live */
static DWORD     g_lastCompat;      /* last forced re-apply (compatibility mode) */
static UINT      g_msgShellHook;
static DWORD     g_lastCloseAt;          /* last close report */
static HWND      g_lastOpened;           /* last window reported as opened, and when */
static DWORD     g_lastOpenedAt;
static BOOL      g_shellHookOk;     /* app open/close notifications are active */
static int       g_prevNtb;         /* taskbar count at the last layout refresh */

/* Millisecond clock. timeGetTime() is precise to 1 ms while IziDock has the
   timer resolution raised (during animations); GetTickCount() only moves in
   15.6 ms steps, which made frames land unevenly. */
static DWORD NowMs(void) { return timeGetTime(); }

/* Diagnostic log: run "IziDock.exe /log" to write IziDock.log next to the exe. */
static FILE     *g_log;
static char      g_scanBuf[32768];  /* element details of the latest scan */
static size_t    g_scanLen;

static void LogF(const char *fmt, ...)
{
    va_list ap;
    if (!g_log) return;
    fprintf(g_log, "%10lu ", (unsigned long)NowMs());
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static void ScanBufF(const char *fmt, ...)
{
    va_list ap;
    int n;
    if (!g_log || g_scanLen >= sizeof g_scanBuf - 1) return;
    va_start(ap, fmt);
    n = vsnprintf(g_scanBuf + g_scanLen, sizeof g_scanBuf - g_scanLen, fmt, ap);
    va_end(ap);
    if (n > 0) g_scanLen += (size_t)n;
    if (g_scanLen > sizeof g_scanBuf - 1) g_scanLen = sizeof g_scanBuf - 1;
}

static IUIAutomation             *g_uia;
static IUIAutomationCondition    *g_cond;
static IUIAutomationCacheRequest *g_cache;

/* settings window */
static UINT  g_dlgDpi = 96;
static HFONT g_font;

/* ------------------------------------------------------------------ */
/* Helpers                                                              */
/* ------------------------------------------------------------------ */

static int Clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void DefaultSettings(Settings *s)
{
    int i;
    for (i = 0; i < SEG_COUNT; i++) {
        s->seg[i].vis    = VIS_ALWAYS;
        s->seg[i].radius = 7;
        s->seg[i].top = s->seg[i].bottom = s->seg[i].left = s->seg[i].right = 3;
        s->seg[i].width  = 0;
    }
    s->seg[SEG_WIDGETS].vis = VIS_HOVER;
    s->seg[SEG_TRAY].vis    = VIS_HOVER;
    s->split         = 1;
    s->restoreMax    = 1;
    s->restoreAltTab = 1;
    s->compat        = 1;
    s->animFull      = 1;
    s->autohide      = AH_LEAVE;  /* never touch the Windows setting unless asked */
    s->trayIcon      = 0;
    s->look          = 0;
    s->blur          = 100;
    s->tintRgb       = 0xFB4D46;   /* tart, like the RAM lighting */
    s->tint          = 0;
}

static void BuildIniPath(void)
{
    wchar_t *dot;
    GetModuleFileNameW(NULL, g_iniPath, MAX_PATH);
    dot = wcsrchr(g_iniPath, L'.');
    if (dot) wcscpy(dot, L".ini");
    else     wcscat(g_iniPath, L".ini");
}

static int IniInt(const wchar_t *sec, const wchar_t *key, int def)
{
    return (int)GetPrivateProfileIntW(sec, key, def, g_iniPath);
}

static void IniPut(const wchar_t *sec, const wchar_t *key, int val)
{
    wchar_t buf[32];
    swprintf(buf, 32, L"%d", val);
    WritePrivateProfileStringW(sec, key, buf, g_iniPath);
}

static void ClampSettings(Settings *s)
{
    int i;
    for (i = 0; i < SEG_COUNT; i++) {
        SegSettings *g = &s->seg[i];
        g->vis    = Clamp(g->vis, 0, 2);
        g->radius = Clamp(g->radius, 0, 100);
        g->top    = Clamp(g->top, 0, 50);
        g->bottom = Clamp(g->bottom, 0, 50);
        g->left   = Clamp(g->left, 0, 200);
        g->right  = Clamp(g->right, 0, 200);
        g->width  = Clamp(g->width, 0, 4000);
    }
    s->split         = s->split ? 1 : 0;
    s->restoreMax    = s->restoreMax ? 1 : 0;
    s->restoreAltTab = s->restoreAltTab ? 1 : 0;
    s->compat        = s->compat ? 1 : 0;
    s->animFull      = s->animFull ? 1 : 0;
    s->autohide      = Clamp(s->autohide, 0, 2);
    s->trayIcon      = Clamp(s->trayIcon, 0, 1);
    s->look          = s->look ? 1 : 0;
    s->blur          = Clamp(s->blur, 0, 100);
    s->tintRgb      &= 0xFFFFFF;
    s->tint          = Clamp(s->tint, 0, 100);
}

/* Returns FALSE if no INI file existed yet. */
static BOOL LoadSettings(void)
{
    int i;
    BOOL existed = GetFileAttributesW(g_iniPath) != INVALID_FILE_ATTRIBUTES;
    DefaultSettings(&g_set);
    for (i = 0; i < SEG_COUNT; i++) {
        const wchar_t *n = SEG_NAMES[i];
        SegSettings *g = &g_set.seg[i];
        g->vis    = IniInt(n, L"Visibility", g->vis);
        g->radius = IniInt(n, L"Radius", g->radius);
        g->top    = IniInt(n, L"TopMargin", g->top);
        g->bottom = IniInt(n, L"BottomMargin", g->bottom);
        g->left   = IniInt(n, L"LeftMargin", g->left);
        g->right  = IniInt(n, L"RightMargin", g->right);
        g->width  = IniInt(n, L"Width", g->width);
    }
    g_set.split         = IniInt(L"General", L"Split", g_set.split);
    g_set.restoreMax    = IniInt(L"General", L"RestoreWhenMaximised", g_set.restoreMax);
    g_set.restoreAltTab = IniInt(L"General", L"RestoreOnAltTab", g_set.restoreAltTab);
    g_set.compat        = IniInt(L"General", L"Compatibility", g_set.compat);
    g_set.animFull      = IniInt(L"General", L"AnimateFullTaskbar", g_set.animFull);
    g_set.autohide      = IniInt(L"General", L"AutoHide", g_set.autohide);
    g_set.trayIcon      = IniInt(L"General", L"HideTrayIcon", g_set.trayIcon);
    g_set.look          = IniInt(L"Look", L"BuiltInTransparency", g_set.look);
    g_set.blur          = IniInt(L"Look", L"Blur", g_set.blur);
    {
        wchar_t hex[16];
        GetPrivateProfileStringW(L"Look", L"TintColor", L"", hex, 16, g_iniPath);
        if (hex[0] == L'#') g_set.tintRgb = (int)wcstoul(hex + 1, NULL, 16);
    }
    g_set.tint          = IniInt(L"Look", L"TintStrength", g_set.tint);
    ClampSettings(&g_set);
    return existed;
}

static void SaveSettings(void)
{
    int i;
    for (i = 0; i < SEG_COUNT; i++) {
        const wchar_t *n = SEG_NAMES[i];
        SegSettings *g = &g_set.seg[i];
        IniPut(n, L"Visibility", g->vis);
        IniPut(n, L"Radius", g->radius);
        IniPut(n, L"TopMargin", g->top);
        IniPut(n, L"BottomMargin", g->bottom);
        IniPut(n, L"LeftMargin", g->left);
        IniPut(n, L"RightMargin", g->right);
        IniPut(n, L"Width", g->width);
    }
    IniPut(L"General", L"Split", g_set.split);
    IniPut(L"General", L"RestoreWhenMaximised", g_set.restoreMax);
    IniPut(L"General", L"RestoreOnAltTab", g_set.restoreAltTab);
    IniPut(L"General", L"Compatibility", g_set.compat);
    IniPut(L"General", L"AnimateFullTaskbar", g_set.animFull);
    IniPut(L"General", L"AutoHide", g_set.autohide);
    IniPut(L"General", L"HideTrayIcon", g_set.trayIcon);
    IniPut(L"Look", L"BuiltInTransparency", g_set.look);
    IniPut(L"Look", L"Blur", g_set.blur);
    {
        wchar_t hex[16];
        swprintf(hex, 16, L"#%06X", (unsigned)g_set.tintRgb);
        WritePrivateProfileStringW(L"Look", L"TintColor", hex, g_iniPath);
    }
    IniPut(L"Look", L"TintStrength", g_set.tint);
}

/* ------------------------------------------------------------------ */
/* UI Automation: find where each segment sits on the taskbar           */
/* ------------------------------------------------------------------ */

static void InitUIA(void)
{
    static const int types[] = { 50000 /*Button*/, 50007 /*ListItem*/,
                                 50011 /*MenuItem*/, 50031 /*SplitButton*/ };
    IUIAutomationCondition *conds[4] = { 0 };
    int i, n = 0;

    if (FAILED(CoCreateInstance(&TD_CLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER,
                                &TD_IID_IUIAutomation, (void **)&g_uia)) || !g_uia) {
        g_uia = NULL;
        return;
    }
    for (i = 0; i < 4; i++) {
        VARIANT v;
        VariantInit(&v);
        V_VT(&v) = VT_I4;
        V_I4(&v) = types[i];
        if (SUCCEEDED(IUIAutomation_CreatePropertyCondition(g_uia, UIA_ControlTypePropertyId,
                                                            v, &conds[n])) && conds[n])
            n++;
    }
    if (n > 0)
        IUIAutomation_CreateOrConditionFromNativeArray(g_uia, conds, n, &g_cond);
    for (i = 0; i < n; i++)
        IUIAutomationCondition_Release(conds[i]);

    if (SUCCEEDED(IUIAutomation_CreateCacheRequest(g_uia, &g_cache)) && g_cache) {
        IUIAutomationCacheRequest_AddProperty(g_cache, UIA_BoundingRectanglePropertyId);
        IUIAutomationCacheRequest_AddProperty(g_cache, UIA_AutomationIdPropertyId);
        IUIAutomationCacheRequest_AddProperty(g_cache, UIA_ClassNamePropertyId);
    }
}

static void FreeUIA(void)
{
    if (g_cache) { IUIAutomationCacheRequest_Release(g_cache); g_cache = NULL; }
    if (g_cond)  { IUIAutomationCondition_Release(g_cond);     g_cond = NULL; }
    if (g_uia)   { IUIAutomation_Release(g_uia);               g_uia = NULL; }
}

static BOOL StartsWith(const wchar_t *s, const wchar_t *prefix)
{
    return s && wcsncmp(s, prefix, wcslen(prefix)) == 0;
}

static BOOL Equals(const wchar_t *s, const wchar_t *t)
{
    return s && wcscmp(s, t) == 0;
}

/* Which segment does a taskbar element belong to? -1 = ignore. */
static int Classify(const wchar_t *id, const wchar_t *cls)
{
    if (Equals(id, L"WidgetsButton"))
        return SEG_WIDGETS;
    if (StartsWith(cls, L"SystemTray."))
        return SEG_TRAY;
    if (Equals(id, L"NotificationCenterButton") || Equals(id, L"ShowDesktopButton") ||
        Equals(id, L"SystemTrayIcon"))
        return SEG_TRAY;
    if (Equals(id, L"StartButton") || Equals(id, L"SearchButton") ||
        Equals(id, L"TaskViewButton") || Equals(id, L"CopilotButton") ||
        StartsWith(id, L"Appid:"))
        return SEG_APPS;
    if (StartsWith(cls, L"Taskbar."))
        return SEG_APPS;
    return -1;
}

/* Side taskbars (left / right): all segment logic works in a "turned" frame
   where the taskbar runs left to right, so nothing else needs to know. Turning
   swaps x and y; doing it twice gives the original back. */
static void Turn(RECT *r)
{
    LONG t;
    t = r->left;  r->left  = r->top;    r->top    = t;
    t = r->right; r->right = r->bottom; r->bottom = t;
}

static BOOL IsVerticalRect(const RECT *r) { return (r->bottom - r->top) > (r->right - r->left); }

/* The taskbar's rectangle in the turned frame (unchanged when horizontal). */
static BOOL TaskbarRect(HWND hwnd, RECT *r, BOOL *vert)
{
    BOOL v;
    if (!GetWindowRect(hwnd, r)) return FALSE;
    v = IsVerticalRect(r);
    if (v) Turn(r);
    if (vert) *vert = v;
    return TRUE;
}

static void UnionSeg(RECT *segs, BOOL *has, int seg, const RECT *r)
{
    if (!has[seg]) {
        segs[seg] = *r;
        has[seg] = TRUE;
    } else {
        RECT u;
        UnionRect(&u, &segs[seg], r);
        segs[seg] = u;
    }
}

static BOOL SameLayout(const RECT *a, const BOOL *ah, const RECT *b, const BOOL *bh)
{
    int i;
    for (i = 0; i < SEG_COUNT; i++) {
        if (!ah[i] != !bh[i]) return FALSE;
        if (ah[i] && !EqualRect(&a[i], &b[i])) return FALSE;
    }
    return TRUE;
}

/* Measure where each segment is right now (screen coordinates). */
static void MeasureTaskbar(HWND hwnd, RECT *segs, BOOL *has)
{
    IUIAutomationElement      *root = NULL;
    IUIAutomationElementArray *arr  = NULL;
    RECT wr;
    int  i, n = 0, tbw;
    HWND tn;
    BOOL vert;

    for (i = 0; i < SEG_COUNT; i++) { has[i] = FALSE; SetRectEmpty(&segs[i]); }
    g_scanLen = 0;
    g_scanBuf[0] = 0;

    if (!GetWindowRect(hwnd, &wr)) return;      /* real screen coordinates here */
    vert = IsVerticalRect(&wr);
    tbw = vert ? wr.bottom - wr.top : wr.right - wr.left;   /* length along the taskbar */

    if (g_uia && g_cond && g_cache &&
        SUCCEEDED(IUIAutomation_ElementFromHandle(g_uia, hwnd, &root)) && root) {
        if (SUCCEEDED(IUIAutomationElement_FindAllBuildCache(root, TreeScope_Descendants,
                                                             g_cond, g_cache, &arr)) && arr) {
            IUIAutomationElementArray_get_Length(arr, &n);
            for (i = 0; i < n; i++) {
                IUIAutomationElement *el = NULL;
                RECT r, ix;
                BSTR id = NULL, cls = NULL;
                int seg;

                if (FAILED(IUIAutomationElementArray_GetElement(arr, i, &el)) || !el)
                    continue;
                memset(&r, 0, sizeof r);
                if (SUCCEEDED(IUIAutomationElement_get_CachedBoundingRectangle(el, &r)) &&
                    r.right > r.left && r.bottom > r.top &&
                    (vert ? r.bottom - r.top : r.right - r.left) <= tbw / 2 &&   /* skip big containers */
                    IntersectRect(&ix, &r, &wr)) {
                    IUIAutomationElement_get_CachedAutomationId(el, &id);
                    IUIAutomationElement_get_CachedClassName(el, &cls);
                    seg = Classify(id, cls);
                    if (vert) Turn(&ix);
                    if (seg >= 0) UnionSeg(segs, has, seg, &ix);
                    ScanBufF("      seg=%d [%ld..%ld x %ld..%ld] id=%ls cls=%ls\n",
                             seg, r.left, r.right, r.top, r.bottom,
                             id ? id : L"", cls ? cls : L"");
                    if (id)  SysFreeString(id);
                    if (cls) SysFreeString(cls);
                }
                IUIAutomationElement_Release(el);
            }
            IUIAutomationElementArray_Release(arr);
        }
        IUIAutomationElement_Release(root);
    }

    /* Fallback / complement for the tray: the classic tray window. */
    tn = FindWindowExW(hwnd, NULL, L"TrayNotifyWnd", NULL);
    if (tn && IsWindowVisible(tn)) {
        RECT r, ix;
        if (GetWindowRect(tn, &r) && r.right > r.left &&
            (vert ? r.bottom - r.top : r.right - r.left) <= tbw / 2 &&
            IntersectRect(&ix, &r, &wr)) {
            if (vert) Turn(&ix);
            UnionSeg(segs, has, SEG_TRAY, &ix);
        }
    }
}

/* Measure, but only adopt a new layout once two scans in a row agree, so
   icons caught mid-slide (Windows animates them) are never applied.
   Returns TRUE while a change is waiting for confirmation. */
static float EaseOut(float t)
{
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
}

/* Windows' icon slide curve, fitted from the logs: cubic-bezier(0.4, 0, 0.2, 1),
   a quick start and a long gentle stop. */
static float BezCoord(float s, float a, float b)
{
    float r = 1.0f - s;
    return 3.0f * r * r * s * a + 3.0f * r * s * s * b + s * s * s;
}

static float EaseInOut(float u, float x1, float x2)
{
    float lo = 0.0f, hi = 1.0f, s;
    int k;
    if (u <= 0.0f) return 0.0f;
    if (u >= 1.0f) return 1.0f;
    for (k = 0; k < 24; k++) {                 /* solve x(s) = u */
        s = (lo + hi) * 0.5f;
        if (BezCoord(s, x1, x2) < u) lo = s; else hi = s;
    }
    return BezCoord((lo + hi) * 0.5f, 0.0f, 1.0f);
}

static float InvEaseInOut(float p, float x1, float x2)
{
    float lo = 0.0f, hi = 1.0f, u;
    int k;
    if (p <= 0.0f) return 0.0f;
    if (p >= 1.0f) return 1.0f;
    for (k = 0; k < 24; k++) {                 /* solve EaseInOut(u) = p */
        u = (lo + hi) * 0.5f;
        if (EaseInOut(u, x1, x2) < p) lo = u; else hi = u;
    }
    return (lo + hi) * 0.5f;
}

/* Where segment i is drawn right now, including any glide in progress. */
static void CurSegRect(Taskbar *tb, int i, DWORD now, RECT *out)
{
    float e;
    float t;
    *out = tb->seg[i];
    if (!tb->gliding[i]) return;
    if (tb->glideMode[i] == GL_TRACK) {
        t = (float)(now - tb->glideStart[i]) / (float)TRACK_MS;
        e = t >= 1.0f ? 1.0f : t;                    /* linear */
    } else if (tb->glideMode[i] == GL_MODEL) {
        if ((LONG)(now - tb->glideStart[i]) < 0) e = 0.0f;
        else e = EaseInOut((float)(now - tb->glideStart[i]) / (float)tb->modelDur,
                           tb->modelX1, tb->modelX2);
    } else if (tb->glideMode[i] == GL_INTRO) {
        t = (float)(now - tb->glideStart[i]) / (float)INTRO_MS;
        if (t >= 1.0f) e = 1.0f;
        else if (t <= 0.0f) e = 0.0f;
        else e = t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);   /* soft start and landing */
    } else {
        e = EaseOut((float)(now - tb->glideStart[i]) / (float)GLIDE_MS);
    }
    if (e >= 1.0f) return;
    out->left   = tb->from[i].left   + (LONG)((tb->seg[i].left   - tb->from[i].left)   * e);
    out->right  = tb->from[i].right  + (LONG)((tb->seg[i].right  - tb->from[i].right)  * e);
    out->top    = tb->from[i].top    + (LONG)((tb->seg[i].top    - tb->from[i].top)    * e);
    out->bottom = tb->from[i].bottom + (LONG)((tb->seg[i].bottom - tb->from[i].bottom) * e);
}

/* Take a new position for one segment, gliding there or jumping. */
static void AdoptSeg(Taskbar *tb, int i, const RECT *r, BOOL has, int mode, DWORD now)
{
    if (mode != GL_NONE && tb->has[i] && has) CurSegRect(tb, i, now, &tb->from[i]);
    else                                      { tb->from[i] = *r; mode = GL_NONE; }
    tb->seg[i]        = *r;
    tb->has[i]        = has;
    tb->pending[i]    = FALSE;
    tb->gliding[i]    = mode != GL_NONE;
    tb->glideMode[i]  = mode;
    tb->glideStart[i] = now;
    if (i == SEG_APPS) tb->layoutOk = has;
}

static BOOL SameSeg(const RECT *a, BOOL ah, const RECT *b, BOOL bh)
{
    if (!ah != !bh) return FALSE;
    return !ah || EqualRect(a, b);
}

/* Start replaying Windows' slide of the left edge from S to F; the rest of
   the segment is already at its final place (target). */
static void StartModel(Taskbar *tb, LONG S, LONG F, const RECT *target, DWORD start,
                       float x1, float x2, DWORD dur)
{
    tb->modelX1  = x1;
    tb->modelX2  = x2;
    tb->modelDur = dur;
    tb->from[SEG_APPS]       = *target;
    tb->from[SEG_APPS].left  = S;
    tb->seg[SEG_APPS]        = *target;
    tb->has[SEG_APPS]        = TRUE;
    tb->layoutOk             = TRUE;
    tb->pending[SEG_APPS]    = FALSE;
    tb->gliding[SEG_APPS]    = TRUE;
    tb->glideMode[SEG_APPS]  = GL_MODEL;
    tb->glideStart[SEG_APPS] = start;          /* when Windows starts its slide */
    tb->model       = TRUE;
    tb->modelSynced = FALSE;
    tb->modelUsed   = TRUE;
    tb->modelS      = S;
    tb->modelF      = F;
    LogF("model start S=%ld F=%ld at %lu", S, F, (unsigned long)start);
}

/* Keep the replay in step with Windows: from where the icons are, work out
   how far into the S-curve they are, and nudge the replay's clock. */
static void SyncModel(Taskbar *tb, LONG x, DWORD now)
{
    float range = (float)(tb->modelF - tb->modelS), p, u;
    DWORD t0;
    LONG  d;
    if (range == 0.0f) return;
    p = (float)(x - tb->modelS) / range;
    if (p < 0.15f || p > 0.85f) return;        /* only the middle carries good timing */
    u  = InvEaseInOut(p, tb->modelX1, tb->modelX2);
    t0 = now - MEASURE_LAG_MS - (DWORD)(u * (float)tb->modelDur);
    d  = (LONG)(t0 - tb->glideStart[SEG_APPS]) / 2;   /* soften... */
    if (d >  SYNC_MAX_MS) d =  SYNC_MAX_MS;            /* ...and cap */
    if (d < -SYNC_MAX_MS) d = -SYNC_MAX_MS;
    tb->glideStart[SEG_APPS] += d;
    tb->modelSynced = TRUE;
    LogF("model sync x=%ld p=%.2f adjust=%ld", x, p, d);
}

static BOOL ScanTaskbar(Taskbar *tb)
{
    RECT  m[SEG_COUNT];
    BOOL  mh[SEG_COUNT];
    DWORD now;
    BOOL  waiting = FALSE;
    int   i;

    MeasureTaskbar(tb->hwnd, m, mh);
    now = NowMs();

    if (g_log && !SameLayout(m, mh, tb->lastMeas, tb->lastMeasHas)) {
        LogF("measure tb=%p apps=%d[%ld..%ld] tray=%d[%ld..%ld] widgets=%d[%ld..%ld]",
             (void *)tb->hwnd,
             mh[SEG_APPS], m[SEG_APPS].left, m[SEG_APPS].right,
             mh[SEG_TRAY], m[SEG_TRAY].left, m[SEG_TRAY].right,
             mh[SEG_WIDGETS], m[SEG_WIDGETS].left, m[SEG_WIDGETS].right);
        fputs(g_scanBuf, g_log);
        fflush(g_log);
        memcpy(tb->lastMeas, m, sizeof m);
        memcpy(tb->lastMeasHas, mh, sizeof mh);
    }

    if (!tb->layoutOk) {                       /* first measurement: take it */
        RECT wr;
        LogF("adopt (first)");
        for (i = 0; i < SEG_COUNT; i++) AdoptSeg(tb, i, &m[i], mh[i], GL_NONE, now);
        /* Instead of cutting the taskbar at once, shrink it from full width
           into the dock. */
        if (g_set.animFull && g_set.split && mh[SEG_APPS] && TaskbarRect(tb->hwnd, &wr, NULL)) {
            tb->from[SEG_APPS]       = m[SEG_APPS];
            tb->from[SEG_APPS].left  = wr.left;
            tb->from[SEG_APPS].right = wr.right;
            tb->gliding[SEG_APPS]    = TRUE;
            tb->glideMode[SEG_APPS]  = GL_INTRO;
            tb->glideStart[SEG_APPS] = now;
            LogF("intro: shrink from [%ld..%ld]", wr.left, wr.right);
        }
        return FALSE;
    }

    for (i = 0; i < SEG_COUNT; i++) {
        /* While replaying Windows' slide, measurements only keep it in sync. */
        if (i == SEG_APPS && tb->model) {
            if ((LONG)(now - tb->glideStart[i]) >= (LONG)tb->modelDur) {
                tb->model = FALSE;                 /* replay done: back to normal */
            } else {
                if (mh[i]) SyncModel(tb, m[i].left, now);
                tb->pending[i] = FALSE;
                continue;
            }
        }

        if (SameSeg(&m[i], mh[i], &tb->seg[i], tb->has[i])) {   /* not moved */
            tb->pending[i] = FALSE;
            continue;
        }

        if (i == SEG_APPS) {
            /* An app just closed: the first new size Windows reports is already
               the final one, so glide there now... */
            if (mh[i] && (LONG)(tb->closeArmUntil - now) > 0) {
                RECT cur, t;
                CurSegRect(tb, i, now, &cur);
                /* A close always pulls the far end in (right, or bottom on a side taskbar). If it hasn't moved yet,
                   Windows is halfway through its update (Notepad): wait for the
                   next measurement instead of taking this one as final. */
                if (cur.right - cur.left > cur.bottom - cur.top
                        ? m[i].right >= cur.right : m[i].bottom >= cur.bottom) {
                    tb->pending[i] = FALSE;
                    waiting = TRUE;
                    continue;
                }
                tb->lockFinal     = m[i];
                tb->closeArmUntil = now;
                tb->appsLockUntil = now + CLOSE_LOCK_MS;
                /* Windows reports the final layout before it animates it: the
                   right end shrinks at once, but the icons on the left stay put
                   for a moment. So shrink the right side now and hold the left. */
                tb->holdLeft    = cur.left;
                tb->holdingLeft = cur.left < m[i].left;
                tb->sawSwing    = FALSE;
                t = m[i];
                if (tb->holdingLeft) t.left = tb->holdLeft;
                LogF("close: final=[%ld..%ld] show=[%ld..%ld]", m[i].left, m[i].right, t.left, t.right);
                AdoptSeg(tb, i, &t, TRUE, GL_EASE, now);
                continue;
            }
            /* ...then follow the slide on the left once Windows starts it. */
            if ((LONG)(tb->appsLockUntil - now) > 0) {
                RECT t = tb->lockFinal;
                BOOL glide = TRUE;
                tb->pending[i] = FALSE;
                waiting = TRUE;          /* keep measuring fast until the lock ends */
                if (tb->holdingLeft) {
                    if (mh[i] && m[i].left < tb->lockFinal.left && !tb->modelUsed &&
                        m[i].left > tb->holdLeft) {
                        /* Windows has started sliding the icons right: replay
                           the same S-curve from where they were to the end. */
                        RECT target = tb->lockFinal;
                        tb->sawSwing    = TRUE;
                        tb->holdingLeft = FALSE;
                        /* The slide normally starts CLOSE_DELAY_MS after the close
                           report, but some apps (the NVIDIA App) report their close
                           50-60 ms before the taskbar reacts. How far the icons have
                           moved by now tells when it really started. */
                        DWORD start = tb->eventTick + CLOSE_DELAY_MS;
                        float p = (float)(m[i].left - tb->holdLeft) /
                                  (float)(tb->lockFinal.left - tb->holdLeft);
                        DWORD seen = now - (DWORD)(InvEaseInOut(p, CLOSE_X1, CLOSE_X2) * (float)CLOSE_MS);
                        LONG  late = (LONG)(seen - start);
                        if (late > -60 && late < 250) start = seen;
                        LogF("close: slide started %ld ms after the usual time", late);
                        StartModel(tb, tb->holdLeft, tb->lockFinal.left, &target, start,
                                   CLOSE_X1, CLOSE_X2, CLOSE_MS);
                        SyncModel(tb, m[i].left, now);
                        continue;
                    }
                    if (mh[i] && m[i].left < tb->lockFinal.left) {
                        /* The icons are sliding right: lead by half the last
                           step, but never past the known final position and
                           never back to the left. */
                        LONG lead = m[i].left;
                        if (tb->trackValid && m[i].left > tb->trackPrev)
                            lead += (m[i].left - tb->trackPrev) / 2;
                        if (lead > tb->lockFinal.left) lead = tb->lockFinal.left;
                        if (tb->sawSwing && lead < tb->seg[i].left) lead = tb->seg[i].left;
                        tb->trackPrev  = m[i].left;
                        tb->trackValid = TRUE;
                        tb->sawSwing   = TRUE;
                        t.left = lead;
                        glide = FALSE;
                    } else if (tb->sawSwing) {
                        tb->holdingLeft = FALSE;          /* slide finished */
                    } else {
                        t.left = tb->holdLeft;            /* not started yet: hold */
                    }
                }
                if (mh[i] && m[i].right > t.right) t.right = m[i].right;
                if (!EqualRect(&t, &tb->seg[i])) {
                    LogF("close: show apps=[%ld..%ld]", t.left, t.right);
                    AdoptSeg(tb, i, &t, TRUE, glide ? GL_EASE : GL_NONE, now);
                }
                continue;
            }
        }

        /* An app just opened with centred icons: the right end jumps to its
           final spot and the left edge slides out by the same amount, so
           replay that slide instead of chasing it. */
        if (i == SEG_APPS && mh[i] && tb->has[i] && (LONG)(g_followUntil - now) > 0 &&
            !tb->modelUsed && m[i].right > tb->openBase.right) {
            RECT wr;
            if (TaskbarRect(tb->hwnd, &wr, NULL) && tb->openBase.left - wr.left > 150) {
                LONG S = tb->openBase.left;
                LONG F = S - (m[i].right - tb->openBase.right);
                RECT target = m[i];
                target.left = F;
                StartModel(tb, S, F, &target, tb->eventTick + OPEN_DELAY_MS,
                           OPEN_X1, OPEN_X2, OPEN_MS);
                /* Windows reports the new icon's final spot at once, but on
                   screen the row widens on both sides over the same slide:
                   let the right edge ride the same curve. */
                tb->from[SEG_APPS].right = tb->openBase.right;
                SyncModel(tb, m[i].left, now);
                continue;
            }
        }

        /* An app just opened: Windows only ever widens the icon row while the
           new icon slides in, so follow it live instead of waiting. */
        if (i == SEG_APPS && mh[i] && tb->has[i] && (LONG)(g_followUntil - now) > 0 &&
            m[i].left <= tb->seg[i].left && m[i].right >= tb->seg[i].right) {
            /* Lead the left edge by half of the last step, so the shape lands
               where the icons are by the time it is drawn; only ever outward. */
            RECT t = m[i];
            if (tb->trackValid && tb->trackPrev > m[i].left)
                t.left = m[i].left - (tb->trackPrev - m[i].left) / 2;
            /* Centred icons grow equally on both sides, and the right end jumps
               to its final spot at once, so the left edge will stop exactly
               that far out: never lead past it (avoids the end bounce). */
            if (m[i].right > tb->openBase.right) {
                LONG finalLeft = tb->openBase.left - (m[i].right - tb->openBase.right);
                if (t.left < finalLeft) t.left = finalLeft;
            }
            if (t.left > tb->seg[i].left) t.left = tb->seg[i].left;
            tb->trackPrev  = m[i].left;
            tb->trackValid = TRUE;
            LogF("follow apps=[%ld..%ld] show=%ld", m[i].left, m[i].right, t.left);
            AdoptSeg(tb, i, &t, TRUE, GL_NONE, now);
            continue;
        }

        /* Otherwise wait until this segment has held still, then glide there. */
        if (!tb->pending[i] || !SameSeg(&m[i], mh[i], &tb->pend[i], tb->pendHas[i])) {
            if (!tb->pending[i]) tb->pendFirst[i] = now;
            tb->pend[i]      = m[i];
            tb->pendHas[i]   = mh[i];
            tb->pending[i]   = TRUE;
            tb->pendSince[i] = now;
            /* Safety net: if the segment has kept moving for too long (e.g. many
               apps reopening at login), take the newest width anyway. */
            if (now - tb->pendFirst[i] >= MAX_UNSETTLED_MS) {
                LogF("adopt seg=%d [%ld..%ld] (safety net, unsettled %lu ms)", i,
                     m[i].left, m[i].right, (unsigned long)(now - tb->pendFirst[i]));
                AdoptSeg(tb, i, &m[i], mh[i], GL_EASE, now);
                continue;
            }
            waiting = TRUE;
            continue;
        }
        if (now - tb->pendSince[i] >= STABLE_MS) {
            LogF("adopt seg=%d [%ld..%ld] after %lu ms still", i, m[i].left, m[i].right,
                 (unsigned long)(now - tb->pendSince[i]));
            AdoptSeg(tb, i, &m[i], mh[i], GL_EASE, now);
            continue;
        }
        waiting = TRUE;
    }
    return waiting;
}

/* ------------------------------------------------------------------ */
/* Taskbar discovery                                                    */
/* ------------------------------------------------------------------ */

typedef struct { HWND h[MAX_TB]; int n; } HwndList;

static BOOL CALLBACK EnumTaskbarsProc(HWND h, LPARAM lp)
{
    HwndList *list = (HwndList *)lp;
    wchar_t cls[64];
    if (list->n >= MAX_TB) return FALSE;
    if (GetClassNameW(h, cls, 64) &&
        (wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0))
        list->h[list->n++] = h;
    return TRUE;
}

static void FindTaskbars(HwndList *list)
{
    list->n = 0;
    EnumWindows(EnumTaskbarsProc, (LPARAM)list);
}

/* Rebuild g_tb from the current taskbar windows, keeping state for known ones. */
static void SyncTaskbars(void)
{
    HwndList list;
    Taskbar  next[MAX_TB];
    int i, j;

    FindTaskbars(&list);

    /* The window listing sometimes misses a taskbar for a moment. A taskbar
       window that still exists is kept, with its layout; only one that is
       really gone (Explorer restarted) is dropped. */
    for (j = 0; j < g_ntb && list.n < MAX_TB; j++) {
        BOOL found = FALSE;
        for (i = 0; i < list.n; i++) if (list.h[i] == g_tb[j].hwnd) found = TRUE;
        if (!found && IsWindow(g_tb[j].hwnd)) {
            wchar_t cls[64];
            if (GetClassNameW(g_tb[j].hwnd, cls, 64) &&
                (wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0)) {
                LogF("taskbar listing missed tb=%p, kept it", (void *)g_tb[j].hwnd);
                list.h[list.n++] = g_tb[j].hwnd;
            }
        }
    }

    memset(next, 0, sizeof next);
    for (i = 0; i < list.n; i++) {
        next[i].hwnd = list.h[i];
        for (j = 0; j < g_ntb; j++) {
            if (g_tb[j].hwnd == list.h[i]) { next[i] = g_tb[j]; break; }
        }
    }
    memcpy(g_tb, next, sizeof next);
    g_ntb = list.n;
}

static void ResetTaskbarShapes(void)
{
    HwndList list;
    int i;
    FindTaskbars(&list);
    for (i = 0; i < list.n; i++)
        SetWindowRgn(list.h[i], NULL, TRUE);
    for (i = 0; i < g_ntb; i++)
        g_tb[i].applied = FALSE;
}

/* ------------------------------------------------------------------ */
/* Shaping                                                              */
/* ------------------------------------------------------------------ */

static BOOL IsTaskSwitcher(HWND fg)
{
    wchar_t cls[64];
    if (!fg || !GetClassNameW(fg, cls, 64)) return FALSE;
    return wcscmp(cls, L"XamlExplorerHostIslandWindow") == 0 ||
           wcscmp(cls, L"MultitaskingViewFrame") == 0 ||
           wcscmp(cls, L"TaskSwitcherWnd") == 0;
}

/* Windows' own taskbar popups: the hidden-icons flyout, Start, Search, the
   clock/calendar, quick settings, taskbar menus... When one of them is active,
   the window behind it still counts, so the full/dock choice stays as it was. */
static BOOL IsShellPopup(HWND fg)
{
    static const wchar_t *const popups[] = {
        L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd",
        L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow",
        L"Windows.UI.Core.CoreWindow", L"Xaml_WindowedPopupClass",
        L"ControlCenterWindow", L"#32768" /* menus */
    };
    wchar_t cls[64];
    int i;
    if (!fg || !GetClassNameW(fg, cls, 64)) return FALSE;
    for (i = 0; i < (int)(sizeof popups / sizeof popups[0]); i++)
        if (wcscmp(cls, popups[i]) == 0) return TRUE;
    return FALSE;
}

static BOOL IsMaximisedOnMonitorOf(HWND fg, HWND tbHwnd)
{
    wchar_t cls[64];
    if (!fg || !IsZoomed(fg) || !IsWindowVisible(fg)) return FALSE;
    if (GetClassNameW(fg, cls, 64) &&
        (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0))
        return FALSE;
    return MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) ==
           MonitorFromWindow(tbHwnd, MONITOR_DEFAULTTONEAREST);
}

static void ApplyTaskbar(Taskbar *tb, BOOL force)
{
    RECT  wr, rects[SEG_COUNT];
    int   rad[SEG_COUNT];
    int   W, H, nr = 0, i;
    UINT  dpi;
    BOOL  full, havePt;
    HWND  fg;
    POINT pt;
    DWORD now = NowMs();
    float animStep, morph = 0.0f;
    BOOL  vert = FALSE;

    if (!IsWindow(tb->hwnd) || !TaskbarRect(tb->hwnd, &wr, &vert)) return;
    W = wr.right - wr.left;
    H = wr.bottom - wr.top;
    if (W <= 0 || H <= 0) return;

    dpi = GetDpiForWindow(tb->hwnd);
    if (!dpi) dpi = 96;
#define SC(v) MulDiv((v), (int)dpi, 96)

    havePt = GetCursorPos(&pt);
    if (havePt && vert) { LONG t = pt.x; pt.x = pt.y; pt.y = t; }   /* into the turned frame */

    /* Is the cursor near this taskbar? Then tick fast for snappy hover. */
    if (havePt) {
        RECT nearR = wr;
        InflateRect(&nearR, SC(NEAR_PX), SC(NEAR_PX));
        if (PtInRect(&nearR, pt)) g_near = TRUE;
    }

    /* Time since the last animation step (capped so a pause doesn't jump). */
    {
        DWORD dt = tb->lastAnimTick ? now - tb->lastAnimTick : 0;
        if (dt > 100) dt = 100;
        tb->lastAnimTick = now;
        animStep = (float)dt / (float)ANIM_MS;
    }

    fg   = GetForegroundWindow();
    full = g_paused;
    if (!full && g_set.restoreMax) {
        BOOL maxNow = IsMaximisedOnMonitorOf(fg, tb->hwnd);
        if (maxNow) {
            tb->lastMaxWnd = fg;
        } else if (IsShellPopup(fg)) {
            /* A taskbar popup is active: the full taskbar stays only while the
               window behind it is still maximised (not minimised or closed). */
            HWND w = tb->lastMaxWnd;
            maxNow = w && IsWindow(w) && !IsIconic(w) && IsMaximisedOnMonitorOf(w, tb->hwnd);
            if (!maxNow) tb->lastMaxWnd = NULL;
        } else {
            tb->lastMaxWnd = NULL;
        }
        if (maxNow) full = TRUE;
    }
    if (!full && g_set.restoreAltTab && IsTaskSwitcher(fg))               full = TRUE;
    if (g_log && full != tb->lastFullWant) {
        wchar_t cls[64] = L"";
        char cls8[200];
        if (fg) GetClassNameW(fg, cls, 64);
        WideCharToMultiByte(CP_UTF8, 0, cls, -1, cls8, sizeof cls8, NULL, NULL);
        LogF("%s (active window class '%s')", full ? "to full taskbar" : "to dock", cls8);
    }
    tb->lastFullWant = full;

    /* Expand to / shrink from the full taskbar smoothly: draw the dock shape
       morphed toward the full rectangle, and only drop the shape entirely
       once fully expanded. */
    {
        float target = full ? 1.0f : 0.0f, p;
        if (target != tb->fullTarget) {               /* a new switch starts here */
            tb->fullFrom   = tb->fullProg;
            tb->fullTarget = target;
            tb->fullStart  = now - 16;                 /* first frame already moves */
        }
        /* Position from the clock, not from frame steps, so a late frame
           lands where it should and expand and shrink take the same time. */
        {
            float d = (float)(now - tb->fullStart) / (float)FULL_ANIM_MS;
            p = target > tb->fullFrom ? tb->fullFrom + d : tb->fullFrom - d;
            if ((target > tb->fullFrom && p > target) || (target < tb->fullFrom && p < target) ||
                target == tb->fullFrom || !g_set.animFull)
                p = target;
        }
        tb->fullProg = p;
        if (p != target) g_animating = TRUE;
        full = p >= 1.0f;
        if (!full && p > 0.0f) morph = p * p * (3.0f - 2.0f * p);   /* smoothstep */
    }

    memset(rects, 0, sizeof rects);
    memset(rad, 0, sizeof rad);

    if (!full) {
        if (!g_set.split || !tb->layoutOk) {
            /* One rounded rectangle for the whole taskbar, using the Apps settings. */
            const SegSettings *s = &g_set.seg[SEG_APPS];
            rects[0].left   = SC(s->left);
            rects[0].top    = SC(s->top);
            rects[0].right  = W - SC(s->right);
            rects[0].bottom = H - SC(s->bottom);
            rad[0] = SC(s->radius);
            if (rects[0].right > rects[0].left && rects[0].bottom > rects[0].top) nr = 1;
        } else {
            for (i = 0; i < SEG_COUNT; i++) {
                const SegSettings *s = &g_set.seg[i];
                RECT r;
                if (!tb->has[i]) continue;
                if (s->vis == VIS_HIDDEN) continue;

                {
                    RECT cur;
                    CurSegRect(tb, i, now, &cur);   /* includes any glide */
                    r.left  = cur.left  - wr.left - SC(s->left);
                    r.right = cur.right - wr.left + SC(s->right);
                }
                r.top    = SC(s->top);
                r.bottom = H - SC(s->bottom);

                if (s->width > 0) {
                    int w = SC(s->width);
                    if (i == SEG_WIDGETS)      { r.right = r.left + w; }
                    else if (i == SEG_TRAY)    { r.left = r.right - w; }
                    else { int c = (r.left + r.right) / 2; r.left = c - w / 2; r.right = r.left + w; }
                }
                if (r.left < 0) r.left = 0;
                if (r.right > W) r.right = W;
                if (r.right <= r.left || r.bottom <= r.top) continue;

                /* Hover segments appear only while the cursor is over their own
                   spot on the taskbar (full taskbar height, a few px wider). */
                if (s->vis == VIS_HOVER) {
                    RECT  zone;
                    float target, p, e;
                    zone.left   = wr.left + r.left - SC(8);
                    zone.right  = wr.left + r.right + SC(8);
                    zone.top    = wr.top - 2;
                    zone.bottom = wr.bottom + 2;
                    if (havePt && PtInRect(&zone, pt))
                        tb->hoverUntil[i] = now + HOVER_LINGER_MS;
                    target = ((LONG)(tb->hoverUntil[i] - now) > 0) ? 1.0f : 0.0f;

                    /* Move the reveal progress toward the target. */
                    /* Appear instantly (no half-risen frames), sink smoothly. */
                    p = tb->prog[i];
                    if (p < target) { p = target; }
                    else if (p > target) { p -= animStep; if (p < target) p = target; }
                    tb->prog[i] = p;
                    if (p != target) g_animating = TRUE;
                    if (p <= 0.0f) continue;

                    /* Rising window: the full-size rounded segment slides up
                       from below the screen edge (the part still below the
                       taskbar is clipped away), keeping its rounded top
                       corners the whole way. Ease-out cubic. */
                    e = EaseOut(p);
                    if (e < 1.0f) {
                        int off = (int)((r.bottom - r.top) * (1.0f - e));
                        if (off >= r.bottom - r.top) continue;
                        r.top    += off;
                        r.bottom += off;
                    }
                } else {
                    tb->prog[i] = 1.0f;
                }

                rects[nr] = r;
                rad[nr]   = SC(s->radius);
                {   /* a radius can't exceed half the (possibly shrunk) height */
                    int maxR = (r.bottom - r.top) / 2;
                    if (rad[nr] > maxR) rad[nr] = maxR;
                }
                nr++;
            }
        }
        /* Morphing toward the full taskbar: every rect grows to the whole
           taskbar and its corners straighten. */
        if (morph > 0.0f) {
            for (i = 0; i < nr; i++) {
                rects[i].left   = rects[i].left   - (LONG)(rects[i].left * morph);
                rects[i].top    = rects[i].top    - (LONG)(rects[i].top * morph);
                rects[i].right  = rects[i].right  + (LONG)((W - rects[i].right) * morph);
                rects[i].bottom = rects[i].bottom + (LONG)((H - rects[i].bottom) * morph);
                rad[i]          = (int)(rad[i] * (1.0f - morph));
            }
            if (nr == 0) {                      /* nothing shown: grow from the centre */
                rects[0].left = (LONG)(W / 2 * (1.0f - morph));
                rects[0].right = W - rects[0].left;
                rects[0].top = 0; rects[0].bottom = H;
                nr = 1;
            }
        }
    }
#undef SC

    /* Keep ticking fast until every glide has finished. */
    for (i = 0; i < SEG_COUNT; i++) {
        if (!tb->gliding[i]) continue;
        {
            DWORD dur = tb->glideMode[i] == GL_TRACK ? TRACK_MS :
                        tb->glideMode[i] == GL_MODEL ? tb->modelDur :
                        tb->glideMode[i] == GL_INTRO ? INTRO_MS : GLIDE_MS;
            if ((LONG)(now - tb->glideStart[i]) >= (LONG)dur) tb->gliding[i] = FALSE;
            else g_animating = TRUE;
        }
    }

    /* Skip if nothing changed since the last time we shaped this taskbar. */
    if (!force && tb->applied && tb->lastFull == full && tb->lastN == nr &&
        tb->lastW == W && tb->lastH == H &&
        memcmp(tb->lastR, rects, sizeof rects) == 0 &&
        memcmp(tb->lastRad, rad, sizeof rad) == 0)
        return;

    if (g_log) {
        char line[512];
        int  k, len = snprintf(line, sizeof line, "shape tb=%p full=%d n=%d", (void *)tb->hwnd, full, nr);
        for (k = 0; k < nr && len > 0 && len < (int)sizeof line; k++)
            len += snprintf(line + len, sizeof line - len, " [%ld..%ld x %ld..%ld r%d]",
                            rects[k].left, rects[k].right, rects[k].top, rects[k].bottom, rad[k]);
        LogF("%s", line);
    }

    tb->applied  = TRUE;
    tb->lastFull = full;
    tb->lastN    = nr;
    tb->lastW    = W;
    tb->lastH    = H;
    memcpy(tb->lastR, rects, sizeof rects);
    memcpy(tb->lastRad, rad, sizeof rad);

    if (full) {
        SetWindowRgn(tb->hwnd, NULL, TRUE);
    } else {
        HRGN total = CreateRectRgn(0, 0, 0, 0);
        if (vert) for (i = 0; i < nr; i++) Turn(&rects[i]);   /* back to the real frame */
        for (i = 0; i < nr; i++) {
            int d = rad[i] * 2;
            HRGN r = d > 0
                ? CreateRoundRectRgn(rects[i].left, rects[i].top,
                                     rects[i].right + 1, rects[i].bottom + 1, d, d)
                : CreateRectRgn(rects[i].left, rects[i].top, rects[i].right, rects[i].bottom);
            CombineRgn(total, total, r, RGN_OR);
            DeleteObject(r);
        }
        /* The system owns the region after this call; don't delete it. */
        if (!SetWindowRgn(tb->hwnd, total, TRUE))
            DeleteObject(total);
    }
}

static void TickAll(BOOL force)
{
    int  i;
    UINT want;
    g_near = FALSE;
    g_animating = FALSE;
    for (i = 0; i < g_ntb; i++) ApplyTaskbar(&g_tb[i], force);

    /* Tick fast only while it matters; relax again when the cursor is elsewhere. */
    want = (g_near || g_animating) ? FAST_TICK_MS : TICK_MS;
    if (want != g_tickMs && g_hMsg) {
        g_tickMs = want;
        SetTimer(g_hMsg, TIMER_TICK, g_tickMs, NULL);
    }
    UpdateTimerRes();
}

/* Ask Windows to tell us when app windows open and close. When IziDock starts
   very early (e.g. from the Userinit registry key) Explorer may not exist yet,
   so this is retried until it works and redone whenever the taskbar appears. */
static void RegisterShellHook(BOOL force)
{
    if (!g_hMsg) return;
    if (g_shellHookOk && !force) return;
    DeregisterShellHookWindow(g_hMsg);       /* never register twice */
    g_shellHookOk = RegisterShellHookWindow(g_hMsg) &&
                    FindWindowW(L"Shell_TrayWnd", NULL) != NULL;
    LogF("shell hook %s", g_shellHookOk ? "registered" : "not ready, will retry");
}

static void SetLayoutRate(UINT ms)
{
    if (ms != g_layoutMs && g_hMsg) {
        g_layoutMs = ms;
        SetTimer(g_hMsg, TIMER_LAYOUT, g_layoutMs, NULL);
    }
}

/* Use 1 ms timer resolution only while something is moving, so fast
   measuring and animation are accurate; release it as soon as it's quiet. */
static void UpdateTimerRes(void)
{
    BOOL want = (g_layoutMs == FAST_LAYOUT_MS) || (g_layoutMs == MODEL_LAYOUT_MS) ||
                (g_tickMs == FAST_TICK_MS);
    if (want == g_hiRes) return;
    if (want) timeBeginPeriod(1);
    else      timeEndPeriod(1);
    g_hiRes = want;
}

/* Re-measure quickly for a moment (an app window opened or closed). */
static void StartBurst(void)
{
    g_burstUntil = NowMs() + BURST_MS;
    SetLayoutRate(FAST_LAYOUT_MS);
    UpdateTimerRes();
}

static void HookTaskbarReorder(void);

static void RefreshLayout(BOOL force)
{
    int  i;
    BOOL waiting = FALSE;
    DWORD now = NowMs();

    SyncTaskbars();
    if (g_ntb > 0 && g_prevNtb == 0) { RegisterShellHook(TRUE); HookTaskbarReorder(); }   /* taskbar just appeared */
    else if (!g_shellHookOk)          RegisterShellHook(FALSE);  /* keep trying */
    g_prevNtb = g_ntb;
    if (!g_paused && g_set.split)
        for (i = 0; i < g_ntb; i++) {
            Taskbar *tb = &g_tb[i];
            /* While a slide is being replayed, don't measure: each measurement
               blocks drawing for ~15 ms and the timing model needs no help. */
            if (tb->model && (LONG)(now - tb->glideStart[SEG_APPS]) < (LONG)tb->modelDur) {
                waiting = TRUE;
                continue;
            }
            /* Same while switching to or from the full taskbar. */
            if (tb->fullProg != tb->fullTarget) {
                waiting = TRUE;
                continue;
            }
            /* Same while the first shrink-in plays. */
            if (tb->gliding[SEG_APPS] && tb->glideMode[SEG_APPS] == GL_INTRO &&
                (LONG)(now - tb->glideStart[SEG_APPS]) < (LONG)INTRO_MS) {
                waiting = TRUE;
                continue;
            }
            if (ScanTaskbar(tb)) waiting = TRUE;
        }

    /* Compatibility mode re-applies the shape, but at most once a second. */
    if (!force && g_set.compat && now - g_lastCompat >= LAYOUT_MS) force = TRUE;
    if (force) g_lastCompat = now;
    TickAll(force);

    /* Stay fast while a change awaits confirmation or right after an event;
       measure less often while a slide is being replayed, so its frames get
       drawn in between. */
    {
        BOOL anyModel = FALSE;
        for (i = 0; i < g_ntb; i++) if (g_tb[i].model) anyModel = TRUE;
        if (anyModel)
            SetLayoutRate(MODEL_LAYOUT_MS);
        else
            SetLayoutRate((waiting || (LONG)(g_burstUntil - now) > 0) ? FAST_LAYOUT_MS : LAYOUT_MS);
    }
    UpdateTimerRes();
}

/* ------------------------------------------------------------------ */
/* Auto-hide and tray icon                                              */
/* ------------------------------------------------------------------ */

static void ApplyAutoHide(void)
{
    APPBARDATA abd;
    LPARAM want, cur;
    if (g_set.autohide == AH_LEAVE) return;
    memset(&abd, 0, sizeof abd);
    abd.cbSize = sizeof abd;
    abd.hWnd = FindWindowW(L"Shell_TrayWnd", NULL);
    if (!abd.hWnd) return;
    cur  = (LPARAM)SHAppBarMessage(ABM_GETSTATE, &abd);
    want = (g_set.autohide == AH_HIDE) ? ABS_AUTOHIDE : ABS_ALWAYSONTOP;
    if ((cur & ABS_AUTOHIDE) == (want & ABS_AUTOHIDE)) return;
    abd.lParam = want;
    SHAppBarMessage(ABM_SETSTATE, &abd);
}

static void FillNid(NOTIFYICONDATAW *nid)
{
    memset(nid, 0, sizeof *nid);
    nid->cbSize = sizeof *nid;
    nid->hWnd   = g_hMsg;
    nid->uID    = 1;
}

static void UpdateTrayIcon(void)
{
    NOTIFYICONDATAW nid;
    FillNid(&nid);
    if (g_set.trayIcon == 0) {
        nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        nid.uCallbackMessage = WM_APP_TRAY;
        nid.hIcon = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                      GetSystemMetrics(SM_CXSMICON),
                                      GetSystemMetrics(SM_CYSMICON), LR_SHARED);
        if (!nid.hIcon) nid.hIcon = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
        wcscpy(nid.szTip, g_paused ? L"IziDock (paused)" : L"IziDock");
        if (g_trayShown) {
            Shell_NotifyIconW(NIM_MODIFY, &nid);
        } else if (Shell_NotifyIconW(NIM_ADD, &nid)) {
            g_trayShown = TRUE;
        }
    } else if (g_trayShown) {
        Shell_NotifyIconW(NIM_DELETE, &nid);
        g_trayShown = FALSE;
    }
}

static void RemoveTrayIcon(void)
{
    NOTIFYICONDATAW nid;
    if (!g_trayShown) return;
    FillNid(&nid);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_trayShown = FALSE;
}

static void ShowTrayMenu(void)
{
    POINT pt;
    HMENU m = CreatePopupMenu();
    if (!m) return;
    AppendMenuW(m, MF_STRING, ID_MENU_SETTINGS, L"Settings...");
    AppendMenuW(m, MF_STRING | (g_paused ? MF_CHECKED : 0), ID_MENU_PAUSE, L"Pause");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_MENU_EXIT, L"Exit");
    SetMenuDefaultItem(m, ID_MENU_SETTINGS, FALSE);
    GetCursorPos(&pt);
    SetForegroundWindow(g_hMsg);
    TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, g_hMsg, NULL);
    PostMessageW(g_hMsg, WM_NULL, 0, 0);
    DestroyMenu(m);
}

/* ------------------------------------------------------------------ */
/* Start with Windows (per-user Run key, no admin rights needed)        */
/* ------------------------------------------------------------------ */

static const wchar_t RUN_KEY[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

static BOOL IsStartupEnabled(void)
{
    HKEY k;
    BOOL on = FALSE;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_QUERY_VALUE, &k) == ERROR_SUCCESS) {
        on = RegQueryValueExW(k, APP_NAME, NULL, NULL, NULL, NULL) == ERROR_SUCCESS;
        RegCloseKey(k);
    }
    return on;
}

static void SetStartup(BOOL on)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS)
        return;
    if (on) {
        wchar_t exe[MAX_PATH], val[MAX_PATH + 4];
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        swprintf(val, MAX_PATH + 4, L"\"%ls\"", exe);
        RegSetValueExW(k, APP_NAME, 0, REG_SZ, (const BYTE *)val,
                       (DWORD)((wcslen(val) + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, APP_NAME);
    }
    RegCloseKey(k);
}

/* If "start when I sign in" is on but points to an exe that no longer exists
   (the IziDock folder was moved or renamed), point it at this exe instead.
   It never creates the entry and never changes one whose exe still exists. */
static void RepairStartupPath(void)
{
    HKEY k;
    wchar_t val[2 * MAX_PATH], path[MAX_PATH], exe[MAX_PATH], fixed[3 * MAX_PATH];
    const wchar_t *src, *args;
    DWORD type, size = sizeof val - sizeof(wchar_t);
    size_t n;

    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS)
        return;
    memset(val, 0, sizeof val);
    if (RegQueryValueExW(k, APP_NAME, NULL, &type, (BYTE *)val, &size) != ERROR_SUCCESS ||
        type != REG_SZ) {
        RegCloseKey(k);
        return;                       /* not enabled: leave it alone */
    }
    RegCloseKey(k);

    /* The value is "C:\path\IziDock.exe", maybe followed by arguments (/log). */
    if (val[0] == L'"') {
        const wchar_t *q;
        src = val + 1;
        q = wcschr(src, L'"');
        n = q ? (size_t)(q - src) : wcslen(src);
        args = q ? q + 1 : L"";
    } else {
        const wchar_t *sp = wcschr(val, L' ');
        src = val;
        n = sp ? (size_t)(sp - val) : wcslen(val);
        args = sp ? sp : L"";
    }
    if (n == 0 || n >= MAX_PATH) return;
    wcsncpy(path, src, n);
    path[n] = 0;

    if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) return;   /* still there */

    GetModuleFileNameW(NULL, exe, MAX_PATH);
    swprintf(fixed, 3 * MAX_PATH, L"\"%ls\"%ls", exe, args);         /* keep any arguments */
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
        RegSetValueExW(k, APP_NAME, 0, REG_SZ, (const BYTE *)fixed,
                       (DWORD)((wcslen(fixed) + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
        LogF("startup entry pointed to a missing exe, repaired");
    }
}

/* ------------------------------------------------------------------ */
/* Built-in transparency                                                */
/* ------------------------------------------------------------------ */
/* Two layers:
   - the clear base: the taskbar window itself made see-through (the window
     compositor's "transparent" effect, set here from outside Explorer; it
     ignores the window's shape, so it stays uncoloured);
   - the blur: Windows' own taskbar brush (an acrylic blur), with its tint turned
     off. That brush lives inside Explorer's XAML, so a small helper, IziTap.dll,
     is loaded into Explorer through Windows' XAML diagnostics interface and fades
     it on request: 100 = full blur, 0 = gone (only the clear base remains).
   Everything is put back as Windows had it when IziDock pauses, quits, or the
   option is switched off. */

#define TAP_CLASS L"IziTap.Msg"
static const GUID CLSID_IziTap = { 0x6e3a1c52, 0x7b0e, 0x4e8b, { 0x9f, 0x3a, 0x1d, 0x2c, 0x5b, 0x7a, 0x9e, 0x41 } };

typedef struct { int state, flags; DWORD color; int anim; } AccentPolicy;
typedef struct { int attrib; void *data; SIZE_T size; } WcaData;
typedef BOOL (WINAPI *SwcaFn)(HWND, WcaData *);
typedef HRESULT (WINAPI *IxdeFn)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, CLSID, LPCWSTR);

static DWORD g_tapPid;          /* the Explorer we loaded the helper into */
static int   g_tapTries;
static DWORD g_tapLoadTick;     /* when we last asked Explorer to load it */
static UINT  g_msgTapReady;     /* the helper announces itself with this */
static BOOL  g_preview;          /* the settings window is showing unapplied look changes */
static BOOL  g_baseOn;
static BOOL  g_quitting;         /* shutting down: Windows' look is back, leave it */

/* The look in effect: what's being previewed in the settings window, else the saved one. */
static const Settings *LookSet(void) { return g_preview ? &g_edit : &g_set; }
static BOOL LookActive(void) { return LookSet()->look && !g_paused; }

static HWND TapWindow(void) { return FindWindowExW(HWND_MESSAGE, NULL, TAP_CLASS, NULL); }

/* The clear base on every taskbar (or Windows' normal look when off). */
static void SetClearBase(BOOL on)
{
    static SwcaFn swca;
    HwndList list;
    AccentPolicy a;
    WcaData d;
    int i;
    if (!swca) swca = (SwcaFn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
    if (!swca) return;
    if (!on && !g_baseOn) return;
    memset(&a, 0, sizeof a);
    /* Fully clear and uncoloured: this effect ignores IziDock's rounded shape,
       so any colour here would spill outside the segments. The tint is drawn by
       the helper on the blur layer instead, which stays inside them. */
    if (on) { a.state = 2; a.flags = 2; a.color = 0; }
    d.attrib = 19;                                          /* WCA_ACCENT_POLICY */
    d.data = &a; d.size = sizeof a;
    FindTaskbars(&list);
    for (i = 0; i < list.n; i++) swca(list.h[i], &d);
    g_baseOn = on;
}

/* Load IziTap.dll (next to IziDock.exe) into Explorer. */
static BOOL LoadHelper(void)
{
    wchar_t dll[MAX_PATH], name[64], *slash;
    HWND tray = FindWindowW(L"Shell_TrayWnd", NULL);
    DWORD pid = 0, n;
    HMODULE xaml;
    IxdeFn init;
    HRESULT hr = E_FAIL;

    GetModuleFileNameW(NULL, dll, MAX_PATH);
    slash = wcsrchr(dll, L'\\');
    if (!slash) return FALSE;
    wcscpy(slash + 1, L"IziTap.dll");
    if (GetFileAttributesW(dll) == INVALID_FILE_ATTRIBUTES) { LogF("IziTap.dll missing"); return FALSE; }
    if (tray) GetWindowThreadProcessId(tray, &pid);
    if (!pid) return FALSE;
    xaml = LoadLibraryExW(L"Windows.UI.Xaml.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    init = xaml ? (IxdeFn)(void *)GetProcAddress(xaml, "InitializeXamlDiagnosticsEx") : NULL;
    if (!init) { LogF("XAML diagnostics not available"); return FALSE; }
    /* Each connection name works once per Explorer; another tool may hold one. */
    for (n = 1; n < 10000; n++) {
        swprintf(name, 64, L"VisualDiagConnection%lu", n);
        hr = init(name, pid, NULL, dll, CLSID_IziTap, NULL);
        if (hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) break;
    }
    LogF("helper load into Explorer %lu: 0x%08lX", pid, (unsigned long)hr);
    g_tapLoadTick = GetTickCount();
    if (SUCCEEDED(hr)) g_tapPid = pid;
    return SUCCEEDED(hr);
}

/* Tell the helper what to show: the blur value, or Windows' own look. */
static BOOL TellHelper(void)
{
    HWND w = TapWindow();
    WPARAM v;
    if (!w) return FALSE;
    if (!LookActive()) v = 0xFFFF;
    else {
        v = (WPARAM)LookSet()->blur;
        PostMessageW(w, WM_APP + 2, (WPARAM)LookSet()->tintRgb, LookSet()->tint);
    }
    PostMessageW(w, WM_APP + 1, v, 0);
    if (g_log) PostMessageW(w, WM_APP + 4, 1, 0);     /* helper writes iztap.log too */
    return TRUE;
}

/* Bring everything in line with the settings. */
static void UpdateLook(void)
{
    BOOL want;
    if (g_quitting) return;
    want = LookActive();
    SetClearBase(want);
    if (TellHelper()) return;
    if (!want) return;                          /* nothing loaded, nothing to undo */
    /* Not loaded yet (first start, or Explorer restarted): load it now; it
       announces itself when ready (IziTap.Ready). The timer is only a fallback,
       e.g. right after login while Explorer is still starting. */
    g_tapTries = 0;
    {
        DWORD pid = 0;
        HWND tray = FindWindowW(L"Shell_TrayWnd", NULL);
        if (tray) GetWindowThreadProcessId(tray, &pid);
        if (pid && pid != g_tapPid) LoadHelper();
    }
    SetTimer(g_hMsg, TIMER_TAP, 150, NULL);
}

static void TapTimer(void)
{
    DWORD pid = 0;
    HWND tray = FindWindowW(L"Shell_TrayWnd", NULL);
    if (TellHelper()) { KillTimer(g_hMsg, TIMER_TAP); return; }
    if (++g_tapTries > 400) { KillTimer(g_hMsg, TIMER_TAP); LogF("helper did not come up"); return; }  /* ~60 s */
    if (tray) GetWindowThreadProcessId(tray, &pid);
    /* load once per Explorer; try again only if it still hasn't shown up after 4 s */
    if (pid && (pid != g_tapPid || GetTickCount() - g_tapLoadTick > 4000)) LoadHelper();
}

/* On exit: put Windows' look back right away (the helper stays idle in
   Explorer until Explorer restarts). */
static void RestoreLook(void)
{
    HWND w = TapWindow();
    if (w) SendMessageTimeoutW(w, WM_APP + 1, 0xFFFF, 0, SMTO_ABORTIFHUNG, 2000, NULL);
    SetClearBase(FALSE);
}

/* ------------------------------------------------------------------ */
/* Settings window                                                      */
/* ------------------------------------------------------------------ */

static int S(int v) { return MulDiv(v, (int)g_dlgDpi, 96); }

static HWND MkCtl(HWND parent, const wchar_t *cls, const wchar_t *text, DWORD style,
                  DWORD exStyle, int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
                             S(x), S(y), S(w), S(h), parent, (HMENU)(INT_PTR)id, g_hInst, NULL);
    if (c && g_font) SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}

static void MkLabel(HWND p, const wchar_t *t, int x, int y, int w)
{
    MkCtl(p, L"STATIC", t, SS_LEFT, 0, x, y + 4, w, 20, -1);
}

static void MkEdit(HWND p, int x, int y, int id)
{
    MkCtl(p, L"EDIT", L"", ES_NUMBER | ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
          x, y, 60, 24, id);
}

static void MkCheck(HWND p, const wchar_t *t, int y, int id)
{
    MkCtl(p, L"BUTTON", t, BS_AUTOCHECKBOX | WS_TABSTOP, 0, 12, y, 400, 22, id);
}

static HWND MkCombo(HWND p, int x, int y, int id, const wchar_t **items, int n)
{
    int i;
    HWND c = MkCtl(p, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP | WS_GROUP, 0,
                   x, y, 170, 200, id);
    for (i = 0; i < n; i++) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)items[i]);
    return c;
}

static int GetInt(HWND dlg, int id, int def)
{
    BOOL ok = FALSE;
    UINT v = GetDlgItemInt(dlg, id, &ok, FALSE);
    return ok ? (int)v : def;
}

static void SetCheck(HWND dlg, int id, int on)
{
    SendDlgItemMessageW(dlg, id, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
}

static int GetCheck(HWND dlg, int id)
{
    return SendDlgItemMessageW(dlg, id, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

static void LoadSegControls(HWND dlg, int seg)
{
    const SegSettings *s = &g_edit.seg[seg];
    int i;
    for (i = 0; i < SEG_COUNT; i++) SetCheck(dlg, IDC_SEG0 + i, i == seg);
    SetDlgItemTextW(dlg, IDC_SEGDESC, SEG_DESCS[seg]);
    SendDlgItemMessageW(dlg, IDC_VIS, CB_SETCURSEL, s->vis, 0);
    SetDlgItemInt(dlg, IDC_RADIUS, s->radius, FALSE);
    SetDlgItemInt(dlg, IDC_TOP, s->top, FALSE);
    SetDlgItemInt(dlg, IDC_BOTTOM, s->bottom, FALSE);
    SetDlgItemInt(dlg, IDC_LEFT, s->left, FALSE);
    SetDlgItemInt(dlg, IDC_RIGHT, s->right, FALSE);
    SetDlgItemInt(dlg, IDC_WIDTH, s->width, FALSE);
}

static void SaveSegControls(HWND dlg, int seg)
{
    SegSettings *s = &g_edit.seg[seg];
    LRESULT sel = SendDlgItemMessageW(dlg, IDC_VIS, CB_GETCURSEL, 0, 0);
    if (sel != CB_ERR) s->vis = (int)sel;
    s->radius = GetInt(dlg, IDC_RADIUS, s->radius);
    s->top    = GetInt(dlg, IDC_TOP, s->top);
    s->bottom = GetInt(dlg, IDC_BOTTOM, s->bottom);
    s->left   = GetInt(dlg, IDC_LEFT, s->left);
    s->right  = GetInt(dlg, IDC_RIGHT, s->right);
    s->width  = GetInt(dlg, IDC_WIDTH, s->width);
}

static void LoadGlobalControls(HWND dlg)
{
    SetCheck(dlg, IDC_SPLIT, g_edit.split);
    SetCheck(dlg, IDC_RESTMAX, g_edit.restoreMax);
    SetCheck(dlg, IDC_RESTALT, g_edit.restoreAltTab);
    SetCheck(dlg, IDC_COMPAT, g_edit.compat);
    SetCheck(dlg, IDC_ANIMFULL, g_edit.animFull);
    SendDlgItemMessageW(dlg, IDC_AUTOHIDE, CB_SETCURSEL, g_edit.autohide, 0);
    SendDlgItemMessageW(dlg, IDC_TRAYICON, CB_SETCURSEL, g_edit.trayIcon, 0);
    SetCheck(dlg, IDC_STARTUP, IsStartupEnabled());
    SetCheck(dlg, IDC_LOOK, g_edit.look);
    SendDlgItemMessageW(dlg, IDC_BLUR, TBM_SETPOS, TRUE, g_edit.blur);
    {
        wchar_t t[16];
        swprintf(t, 16, L"%d%%", g_edit.blur);
        SetDlgItemTextW(dlg, IDC_BLURVAL, t);
    }
    SendDlgItemMessageW(dlg, IDC_TINT, TBM_SETPOS, TRUE, g_edit.tint);
    {
        wchar_t t[16];
        swprintf(t, 16, L"%d%%", g_edit.tint);
        SetDlgItemTextW(dlg, IDC_TINTVAL, t);
    }
    InvalidateRect(GetDlgItem(dlg, IDC_TINTSWATCH), NULL, TRUE);
    EnableWindow(GetDlgItem(dlg, IDC_BLUR), g_edit.look);
    EnableWindow(GetDlgItem(dlg, IDC_TINT), g_edit.look);
    EnableWindow(GetDlgItem(dlg, IDC_TINTPICK), g_edit.look);
}

static void SaveGlobalControls(HWND dlg)
{
    LRESULT sel;
    g_edit.split         = GetCheck(dlg, IDC_SPLIT);
    g_edit.restoreMax    = GetCheck(dlg, IDC_RESTMAX);
    g_edit.restoreAltTab = GetCheck(dlg, IDC_RESTALT);
    g_edit.compat        = GetCheck(dlg, IDC_COMPAT);
    g_edit.animFull      = GetCheck(dlg, IDC_ANIMFULL);
    sel = SendDlgItemMessageW(dlg, IDC_AUTOHIDE, CB_GETCURSEL, 0, 0);
    if (sel != CB_ERR) g_edit.autohide = (int)sel;
    sel = SendDlgItemMessageW(dlg, IDC_TRAYICON, CB_GETCURSEL, 0, 0);
    if (sel != CB_ERR) g_edit.trayIcon = (int)sel;
    g_edit.look = GetCheck(dlg, IDC_LOOK);
    g_edit.blur = (int)SendDlgItemMessageW(dlg, IDC_BLUR, TBM_GETPOS, 0, 0);
    g_edit.tint = (int)SendDlgItemMessageW(dlg, IDC_TINT, TBM_GETPOS, 0, 0);
}

static void ApplyFromDialog(HWND dlg)
{
    SaveSegControls(dlg, g_curSeg);
    SaveGlobalControls(dlg);
    ClampSettings(&g_edit);
    g_set = g_edit;
    SaveSettings();
    if (GetCheck(dlg, IDC_STARTUP) != IsStartupEnabled())
        SetStartup(GetCheck(dlg, IDC_STARTUP));
    LoadSegControls(dlg, g_curSeg);   /* show clamped values */
    LoadGlobalControls(dlg);
    ApplyAutoHide();
    UpdateTrayIcon();
    RefreshLayout(TRUE);
    g_preview = FALSE;
    UpdateLook();
}

static void BuildSettingsControls(HWND dlg)
{
    static const wchar_t *visItems[]  = { L"Always show", L"Only when hovered", L"Hidden" };
    static const wchar_t *ahItems[]   = { L"Leave as Windows has it", L"Always show", L"Auto-hide" };
    static const wchar_t *trayItems[] = { L"Show", L"Hide" };
    int i;

    MkLabel(dlg, L"Segment:", 12, 12, 70);
    for (i = 0; i < SEG_COUNT; i++)
        MkCtl(dlg, L"BUTTON", SEG_LABELS[i],
              BS_AUTORADIOBUTTON | BS_PUSHLIKE | WS_TABSTOP | (i == 0 ? WS_GROUP : 0), 0,
              90 + i * 108, 10, 104, 28, IDC_SEG0 + i);
    /* Description of the selected segment, filled in by LoadSegControls. */
    MkCtl(dlg, L"STATIC", L"", SS_LEFT, 0, 12, 46, 398, 36, IDC_SEGDESC);

#define Y(v) ((v) + 44)   /* everything below moves down to make room */
    MkLabel(dlg, L"Visibility", 12, Y(52), 120);
    MkCombo(dlg, 140, Y(52), IDC_VIS, visItems, 3);
    MkLabel(dlg, L"Corner radius", 12, Y(86), 120);
    MkEdit(dlg, 140, Y(86), IDC_RADIUS);
    MkLabel(dlg, L"Top margin", 12, Y(118), 120);
    MkEdit(dlg, 140, Y(118), IDC_TOP);
    MkLabel(dlg, L"Bottom margin", 220, Y(118), 110);
    MkEdit(dlg, 338, Y(118), IDC_BOTTOM);
    MkLabel(dlg, L"Left padding", 12, Y(150), 120);
    MkEdit(dlg, 140, Y(150), IDC_LEFT);
    MkLabel(dlg, L"Right padding", 220, Y(150), 110);
    MkEdit(dlg, 338, Y(150), IDC_RIGHT);
    MkLabel(dlg, L"Width (0 = auto)", 12, Y(182), 125);
    MkEdit(dlg, 140, Y(182), IDC_WIDTH);

    MkCheck(dlg, L"Split taskbar into segments (dock mode)", Y(224), IDC_SPLIT);
    MkCheck(dlg, L"When a window is maximised, restore the taskbar", Y(250), IDC_RESTMAX);
    MkCheck(dlg, L"When Alt+Tab or Win+Tab is pressed, restore the taskbar", Y(276), IDC_RESTALT);
    MkCheck(dlg, L"Improve compatibility with TranslucentTB and other mods", Y(302), IDC_COMPAT);
    MkCheck(dlg, L"Animate switching between the dock and the full taskbar", Y(328), IDC_ANIMFULL);
    MkCheck(dlg, L"Start IziDock when I sign in to Windows", Y(354), IDC_STARTUP);

    MkLabel(dlg, L"Auto-hide", 12, Y(390), 120);
    MkCombo(dlg, 140, Y(390), IDC_AUTOHIDE, ahItems, 3);
    MkLabel(dlg, L"Tray icon", 12, Y(424), 120);
    MkCombo(dlg, 140, Y(424), IDC_TRAYICON, trayItems, 2);

    MkCheck(dlg, L"Built-in transparency (use instead of TranslucentTB)", Y(462), IDC_LOOK);
    MkLabel(dlg, L"Blur", 12, Y(490), 120);
    {
        HWND tb = MkCtl(dlg, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, 0,
                        132, Y(488), 220, 30, IDC_BLUR);
        SendMessageW(tb, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        SendMessageW(tb, TBM_SETPAGESIZE, 0, 10);
    }
    MkCtl(dlg, L"STATIC", L"", SS_LEFT, 0, 358, Y(494), 52, 20, IDC_BLURVAL);
    MkCtl(dlg, L"STATIC", L"0% = fully clear, 100% = full blur", SS_LEFT, 0, 140, Y(520), 270, 20, -1);

    MkLabel(dlg, L"Tint colour", 12, Y(548), 120);
    MkCtl(dlg, L"STATIC", L"", SS_NOTIFY | WS_BORDER, 0, 140, Y(548), 44, 26, IDC_TINTSWATCH);
    MkCtl(dlg, L"BUTTON", L"Choose...", BS_PUSHBUTTON | WS_TABSTOP, 0, 192, Y(546), 92, 30, IDC_TINTPICK);
    MkLabel(dlg, L"Tint strength", 12, Y(586), 120);
    {
        HWND tb = MkCtl(dlg, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, 0,
                        132, Y(584), 220, 30, IDC_TINT);
        SendMessageW(tb, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        SendMessageW(tb, TBM_SETPAGESIZE, 0, 10);
    }
    MkCtl(dlg, L"STATIC", L"", SS_LEFT, 0, 358, Y(590), 52, 20, IDC_TINTVAL);

    MkCtl(dlg, L"BUTTON", L"Apply", BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 218, Y(630), 92, 30, IDC_APPLY);
    MkCtl(dlg, L"BUTTON", L"Close", BS_PUSHBUTTON | WS_TABSTOP, 0, 318, Y(630), 92, 30, IDC_CLOSE);
#undef Y
}

static LRESULT CALLBACK SettingsProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        NONCLIENTMETRICSW ncm;
        RECT rc;
        DWORD style = (DWORD)GetWindowLongPtrW(h, GWL_STYLE);

        g_dlgDpi = GetDpiForWindow(h);
        if (!g_dlgDpi) g_dlgDpi = 96;
        memset(&ncm, 0, sizeof ncm);
        ncm.cbSize = sizeof ncm;
        if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0, g_dlgDpi))
            g_font = CreateFontIndirectW(&ncm.lfMessageFont);

        SetRect(&rc, 0, 0, S(422), S(718));
        AdjustWindowRectExForDpi(&rc, style, FALSE, 0, g_dlgDpi);
        SetWindowPos(h, NULL, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);

        g_edit = g_set;
        BuildSettingsControls(h);
        LoadSegControls(h, g_curSeg);
        LoadGlobalControls(h);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id >= IDC_SEG0 && id < IDC_SEG0 + SEG_COUNT && HIWORD(wp) == BN_CLICKED) {
            int seg = id - IDC_SEG0;
            if (seg != g_curSeg) {
                SaveSegControls(h, g_curSeg);
                g_curSeg = seg;
                LoadSegControls(h, g_curSeg);
            }
            return 0;
        }
        if (id == IDC_LOOK && HIWORD(wp) == BN_CLICKED) {
            BOOL on = GetCheck(h, IDC_LOOK);
            EnableWindow(GetDlgItem(h, IDC_BLUR), on);
            EnableWindow(GetDlgItem(h, IDC_TINT), on);
            EnableWindow(GetDlgItem(h, IDC_TINTPICK), on);
            g_edit.look = on; g_preview = TRUE; UpdateLook();
            return 0;
        }
        if ((id == IDC_TINTPICK || id == IDC_TINTSWATCH) && HIWORD(wp) == BN_CLICKED && GetCheck(h, IDC_LOOK)) {
            static COLORREF custom[16];
            CHOOSECOLORW cc;
            int rgb = g_edit.tintRgb;
            memset(&cc, 0, sizeof cc);
            cc.lStructSize = sizeof cc;
            cc.hwndOwner = h;
            cc.rgbResult = RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
            cc.lpCustColors = custom;
            cc.Flags = CC_RGBINIT | CC_FULLOPEN;
            if (ChooseColorW(&cc)) {
                g_edit.tintRgb = (GetRValue(cc.rgbResult) << 16) | (GetGValue(cc.rgbResult) << 8) | GetBValue(cc.rgbResult);
                if (!g_edit.tint) {                 /* picking a colour with no tint would show nothing */
                    g_edit.tint = 30;
                    SendDlgItemMessageW(h, IDC_TINT, TBM_SETPOS, TRUE, 30);
                    SetDlgItemTextW(h, IDC_TINTVAL, L"30%");
                }
                InvalidateRect(GetDlgItem(h, IDC_TINTSWATCH), NULL, TRUE);
                g_preview = TRUE; UpdateLook();
            }
            return 0;
        }
        if (id == IDC_APPLY || id == IDOK) { ApplyFromDialog(h); return 0; }
        if (id == IDC_CLOSE || id == IDCANCEL) { DestroyWindow(h); return 0; }
        break;
    }
    case WM_HSCROLL:
        if ((HWND)lp == GetDlgItem(h, IDC_BLUR) || (HWND)lp == GetDlgItem(h, IDC_TINT)) {
            /* Live preview while dragging; kept only with Apply. */
            BOOL isBlur = (HWND)lp == GetDlgItem(h, IDC_BLUR);
            int v = (int)SendMessageW((HWND)lp, TBM_GETPOS, 0, 0);
            wchar_t t[16];
            swprintf(t, 16, L"%d%%", v);
            SetDlgItemTextW(h, isBlur ? IDC_BLURVAL : IDC_TINTVAL, t);
            if (isBlur) g_edit.blur = v; else g_edit.tint = v;
            if (GetCheck(h, IDC_LOOK)) { g_preview = TRUE; UpdateLook(); }
        }
        return 0;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == GetDlgItem(h, IDC_TINTSWATCH)) {
            static HBRUSH swatch;
            int rgb = g_edit.tintRgb;
            if (swatch) DeleteObject(swatch);
            swatch = CreateSolidBrush(RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF));
            return (LRESULT)swatch;
        }
        break;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        SetWindowPos(h, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        if (g_font) { DeleteObject(g_font); g_font = NULL; }
        g_hSettings = NULL;
        if (g_preview) { g_preview = FALSE; UpdateLook(); }   /* drop an unapplied preview */
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void OpenSettings(void)
{
    if (g_hSettings) {
        ShowWindow(g_hSettings, SW_RESTORE);
        SetForegroundWindow(g_hSettings);
        return;
    }
    g_hSettings = CreateWindowExW(0, SETTINGS_CLASS, L"IziDock - Configuration",
                                  WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                  CW_USEDEFAULT, CW_USEDEFAULT, 400, 400,
                                  NULL, NULL, g_hInst, NULL);
    if (!g_hSettings) return;

    /* Centre on the monitor under the cursor. */
    {
        POINT pt;
        MONITORINFO mi;
        RECT wr;
        GetCursorPos(&pt);
        mi.cbSize = sizeof mi;
        if (GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi) &&
            GetWindowRect(g_hSettings, &wr)) {
            int w = wr.right - wr.left, hgt = wr.bottom - wr.top;
            SetWindowPos(g_hSettings, NULL,
                         mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - w) / 2,
                         mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - hgt) / 2,
                         0, 0, SWP_NOSIZE | SWP_NOZORDER);
        }
    }
    ShowWindow(g_hSettings, SW_SHOW);
    SetForegroundWindow(g_hSettings);
}

/* ------------------------------------------------------------------ */
/* Hidden main window                                                   */
/* ------------------------------------------------------------------ */

static void Shutdown(void)
{
    g_quitting = TRUE;            /* nothing may re-apply the look from here on */
    KillTimer(g_hMsg, TIMER_TICK);
    KillTimer(g_hMsg, TIMER_LAYOUT);
    KillTimer(g_hMsg, TIMER_TAP);
    if (g_hSettings) DestroyWindow(g_hSettings);
    RestoreLook();
    DeregisterShellHookWindow(g_hMsg);
    if (g_hiRes) { timeEndPeriod(1); g_hiRes = FALSE; }
    ResetTaskbarShapes();
    RemoveTrayIcon();
    if (g_hSettings) DestroyWindow(g_hSettings);
    DestroyWindow(g_hMsg);
}

/* File name (e.g. "Spotify.exe") of the program that owns a window. */
static void WindowExeName(HWND w, wchar_t *out)
{
    wchar_t exe[MAX_PATH];
    const wchar_t *name;
    DWORD pid = 0, len = MAX_PATH;
    HANDLE p;

    wcscpy(out, L"?");
    GetWindowThreadProcessId(w, &pid);
    p = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : NULL;
    if (!p) return;
    if (QueryFullProcessImageNameW(p, 0, exe, &len)) {
        name = wcsrchr(exe, L'\\');
        wcscpy(out, name ? name + 1 : exe);
    }
    CloseHandle(p);
}

static void LogShellWindow(const char *what, HWND w)
{
    wchar_t exe[MAX_PATH], title[128] = L"";
    char exe8[MAX_PATH * 3], title8[128 * 3];
    DWORD pid = 0;

    if (!g_log) return;
    WindowExeName(w, exe);
    GetWindowThreadProcessId(w, &pid);
    GetWindowTextW(w, title, 128);
    WideCharToMultiByte(CP_UTF8, 0, exe, -1, exe8, sizeof exe8, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, title, -1, title8, sizeof title8, NULL, NULL);
    LogF("shell event %s: %s pid=%lu '%s'", what, exe8, (unsigned long)pid, title8);
}

/* Hidden by the desktop compositor (DWM "cloaked"). dwmapi is loaded on first use,
   so the build needs no extra library. */
static BOOL IsCoreWindow(HWND w)
{
    wchar_t cls[64];
    return GetClassNameW(w, cls, 64) && !wcscmp(cls, L"Windows.UI.Core.CoreWindow");
}

static BOOL IsCloakedWindow(HWND w)
{
    typedef HRESULT (WINAPI *DwmGetAttr)(HWND, DWORD, PVOID, DWORD);
    static DwmGetAttr get;
    static BOOL tried;
    DWORD cloaked = 0;
    if (!tried) {
        HMODULE m = LoadLibraryW(L"dwmapi.dll");
        tried = TRUE;
        if (m) get = (DwmGetAttr)(void *)GetProcAddress(m, "DwmGetWindowAttribute");
    }
    if (!get) return FALSE;
    if (FAILED(get(w, 14 /* DWMWA_CLOAKED */, &cloaked, sizeof cloaked))) return FALSE;
    return cloaked != 0;
}

/* An app window opened: its taskbar icon is about to appear, the icon row only
   grows, so follow it live for a moment. */
static void AppOpened(HWND w, const char *how)
{
    DWORD now = NowMs();
    int k;
    if (w && w == g_lastOpened && now - g_lastOpenedAt < 400) return;   /* same window, twice */
    /* A "created" report for a window that is already gone (closing Settings sends
       one): nothing opened, and taking it would hide the close that follows. */
    if (w && !IsWindow(w)) {
        LogShellWindow("ignored (window already gone)", w);
        return;
    }
    /* The inner window of a Store-style app (Settings, Windows Security...): its
       frame window is the one with the taskbar button, and the inner one is also
       "created" again while the app closes. */
    if (w && IsCoreWindow(w)) {
        LogShellWindow("ignored (inner app window)", w);
        return;
    }
    /* Store-style apps (Windows Security, Settings...) live inside a frame window.
       When the frame closes, the app's own hidden window is "created" again, which
       isn't an app opening: it would cancel the close and the dock would only
       shrink back a second later. */
    if (w && now - g_lastCloseAt < 400 && (IsCloakedWindow(w) || !IsWindowVisible(w))) {
        LogShellWindow("ignored (hidden, right after a close)", w);
        return;
    }
    g_lastOpened = w; g_lastOpenedAt = now;
    g_followUntil = now + FOLLOW_MS;
    for (k = 0; k < g_ntb; k++) {
        g_tb[k].closeArmUntil = now; g_tb[k].appsLockUntil = now; g_tb[k].trackValid = FALSE;
        g_tb[k].openBase = g_tb[k].seg[SEG_APPS];
        g_tb[k].model = FALSE; g_tb[k].modelUsed = FALSE;
        g_tb[k].eventTick = now;
    }
    LogShellWindow(how, w);
    if (!g_paused && g_set.split) StartBurst();
}

/* An app window closed: take the first new size at once, then ignore the bounce.
   Apps like the NVIDIA App close in several steps a few hundred ms apart; a step
   that comes while a close is still running only extends it, so the shape doesn't
   restart halfway through Windows' own icon slide. */
static void AppClosed(HWND w, const char *how)
{
    static DWORD lastClose;
    DWORD now = NowMs();
    int k;
    /* Store-style apps hide their own window inside the new frame as they open:
       that isn't a close, and it would cut the opening stretch short. */
    if (g_lastOpenedAt && now - g_lastOpenedAt < 400) {
        LogShellWindow("ignored (right after an open)", w);
        return;
    }
    g_lastCloseAt = now;
    if (lastClose && now - lastClose < 1000) {
        /* another step of the same close: let the running follow-up carry on */
        lastClose = now;
        LogShellWindow("closed (continues)", w);
        if (!g_paused && g_set.split) StartBurst();
        return;
    }
    lastClose = now;
    g_followUntil = now;
    for (k = 0; k < g_ntb; k++) {
        g_tb[k].closeArmUntil = now + CLOSE_ARM_MS; g_tb[k].trackValid = FALSE;
        g_tb[k].model = FALSE; g_tb[k].modelUsed = FALSE;
        g_tb[k].eventTick = now;
    }
    LogShellWindow(how, w);
    if (!g_paused && g_set.split) StartBurst();
}

/* Windows that may get a taskbar button: top-level, not a tool window, and either
   unowned or marked as an app window. Frameless apps (the NVIDIA App, Discord, and
   other Chromium-based apps) have no caption, so the style isn't checked; an extra
   window only means a short burst of quick measuring. */
static BOOL HasTaskbarButton(HWND w)
{
    LONG_PTR ex;
    RECT r;
    if (!w || GetAncestor(w, GA_ROOT) != w) return FALSE;
    ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return FALSE;
    if (ex & WS_EX_APPWINDOW) return TRUE;
    if (GetWindow(w, GW_OWNER) != NULL) return FALSE;
    if (!GetWindowRect(w, &r) || r.right - r.left < 100 || r.bottom - r.top < 100) return FALSE;
    return TRUE;
}

/* Backup for an app that opens without any signal reaching us (the NVIDIA App runs
   with administrator rights, and the taskbar's own signal can go quiet): a window
   that comes to the front for the first time is an app that just opened. Asking for
   the front window costs next to nothing and works for every app. */
static void CheckNewForeground(void)
{
    static HWND last, seen[64];
    static int  n, next;
    HWND w = GetForegroundWindow();
    DWORD now;
    int i;

    if (!w || w == last) return;
    last = w;
    if (!HasTaskbarButton(w) || IsCoreWindow(w)) return;
    /* Forget windows that closed or went to the tray: they count as new next time. */
    for (i = 0; i < n; i++)
        if (seen[i] && seen[i] != w && !IsWindowVisible(seen[i])) seen[i] = NULL;
    for (i = 0; i < n; i++) if (seen[i] == w) return;
    seen[next] = w;
    next = (next + 1) % 64;
    if (n < 64) n++;

    now = NowMs();
    if (now - g_lastOpenedAt < 1500 || now - g_lastCloseAt < 600) return;   /* already handled */
    AppOpened(w, "new in front");
}

/* The shell hook reports new windows, but not an app that was already running and
   just shows its window again (the NVIDIA App from its tray icon, Steam, Discord...).
   Window show/hide events catch those, so the dock stretches at once instead of on
   the next slow check. */
#ifndef EVENT_OBJECT_CLOAKED
#define EVENT_OBJECT_CLOAKED   0x8017
#define EVENT_OBJECT_UNCLOAKED 0x8018
#endif
static void CALLBACK WinShowHide(HWINEVENTHOOK hk, DWORD ev, HWND w, LONG obj, LONG child, DWORD th, DWORD t)
{
    int shown = ev == EVENT_OBJECT_SHOW || ev == EVENT_OBJECT_UNCLOAKED;
    if (obj != OBJID_WINDOW || child != CHILDID_SELF || !g_hMsg) return;
    if (!HasTaskbarButton(w)) return;
    /* The inner window of Store-style apps and of Start/Search: never a taskbar
       button of its own (the app's frame window is the one that counts). */
    if (IsCoreWindow(w)) return;
    /* Chromium-based apps (the NVIDIA App...) appear by being "uncloaked" by the
       desktop compositor rather than shown. */
    PostMessageW(g_hMsg, shown ? WM_APP_WINSHOWN : WM_APP_WINHIDDEN, ev, (LPARAM)w);
}

/* The taskbar's own button list changing ("reorder" on its ReBarWindow32). This
   comes for every app, also ones whose window events never reach us (an app running
   with administrator rights, like the NVIDIA App), a few hundred ms before the new
   icon can be measured. A change right after a close report is that close. */
static void CALLBACK TaskbarReorder(HWINEVENTHOOK hk, DWORD ev, HWND w, LONG obj, LONG child, DWORD th, DWORD t)
{
    wchar_t cls[32] = L"";
    HWND root;
    if (!w || !g_hMsg) return;
    GetClassNameW(w, cls, 32);
    if (wcscmp(cls, L"ReBarWindow32")) return;
    root = GetAncestor(w, GA_ROOT);
    if (!root) return;
    GetClassNameW(root, cls, 32);
    if (wcscmp(cls, L"Shell_TrayWnd") && wcscmp(cls, L"Shell_SecondaryTrayWnd")) return;
    PostMessageW(g_hMsg, WM_APP_TBCHANGED, 0, 0);
}

static HWINEVENTHOOK g_reorderHook;
static DWORD         g_reorderPid;

/* (Re)attach to the taskbar's process; called whenever the taskbar (re)appears. */
static void HookTaskbarReorder(void)
{
    HWND tray = FindWindowW(L"Shell_TrayWnd", NULL);
    DWORD pid = 0;
    if (tray) GetWindowThreadProcessId(tray, &pid);
    if (!pid || pid == g_reorderPid) return;
    if (g_reorderHook) UnhookWinEvent(g_reorderHook);
    g_reorderHook = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER, NULL, TaskbarReorder,
                                    pid, 0, WINEVENT_OUTOFCONTEXT);
    g_reorderPid = g_reorderHook ? pid : 0;
    LogF("taskbar change events %s", g_reorderHook ? "on" : "not available");
}

static LRESULT CALLBACK MsgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_APP_TBCHANGED) {
        if (NowMs() - g_lastCloseAt > 600) AppOpened(NULL, "taskbar changed");
        return 0;
    }
    if (msg == WM_APP_WINSHOWN) {
        if (IsWindowVisible((HWND)lp)) AppOpened((HWND)lp, wp == EVENT_OBJECT_SHOW ? "shown" : "uncloaked");
        return 0;
    }
    if (msg == WM_APP_WINHIDDEN) {
        if (wp == EVENT_OBJECT_CLOAKED || !IsWindowVisible((HWND)lp))
            AppClosed((HWND)lp, wp == EVENT_OBJECT_HIDE ? "hidden" : "cloaked");
        return 0;
    }
    if (g_msgShellHook && msg == g_msgShellHook) {
        /* An app window opened, closed or was replaced: its taskbar icon is
           about to appear or disappear, so start measuring quickly. */
        switch (wp & 0x7FFF) {
        case HSHELL_WINDOWCREATED:
            AppOpened((HWND)lp, "created");
            break;
        case HSHELL_WINDOWDESTROYED:
        case HSHELL_WINDOWREPLACED:
            AppClosed((HWND)lp, "destroyed/replaced");
            break;
        }
        return 0;
    }

    if (g_msgTapReady && msg == g_msgTapReady) {
        /* the helper just came up in Explorer: send the look now */
        if (TellHelper()) KillTimer(h, TIMER_TAP);
        return 0;
    }

    if (g_msgTaskbarCreated && msg == g_msgTaskbarCreated) {
        /* Explorer restarted, or something just refreshed the tray: re-add the
           tray icon and re-apply the shapes. A taskbar that is still the same
           window keeps its layout (no shrink-in); one that is new (Explorer
           really restarted) is picked up fresh by SyncTaskbars. */
        int k;
        LogF("TaskbarCreated received");
        g_trayShown = FALSE;
        UpdateTrayIcon();
        for (k = 0; k < g_ntb; k++) g_tb[k].applied = FALSE;
        RegisterShellHook(TRUE);
        RefreshLayout(TRUE);
        UpdateLook();                 /* a new Explorer needs the helper again */
        return 0;
    }

    switch (msg) {
    case WM_TIMER:
        if (wp == TIMER_TICK) {
            if (!g_paused) { CheckNewForeground(); TickAll(FALSE); }
        } else if (wp == TIMER_LAYOUT) {
            if (!g_paused) RefreshLayout(FALSE);
            if (g_baseOn) SetClearBase(TRUE);     /* Explorer can reset it: keep it on */
        } else if (wp == TIMER_TAP) {
            TapTimer();
        }
        return 0;

    case WM_APP_TRAY:
        switch (LOWORD(lp)) {
        case WM_LBUTTONDBLCLK: OpenSettings(); break;
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:   ShowTrayMenu(); break;
        }
        return 0;

    case WM_APP_SHOWSETTINGS:
        OpenSettings();
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_MENU_SETTINGS:
            OpenSettings();
            break;
        case ID_MENU_PAUSE:
            g_paused = !g_paused;
            if (g_paused) ResetTaskbarShapes();
            else          RefreshLayout(TRUE);
            UpdateLook();
            UpdateTrayIcon();
            break;
        case ID_MENU_EXIT:
            Shutdown();
            break;
        }
        return 0;

    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:
    case WM_DPICHANGED:
        if (!g_paused) RefreshLayout(TRUE);
        return 0;

    case WM_ENDSESSION:
        if (wp) { g_quitting = TRUE; RestoreLook(); ResetTaskbarShapes(); }
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* ------------------------------------------------------------------ */
/* Migration from the old name (TinyDock)                               */
/* ------------------------------------------------------------------ */

#define OLD_NAME      L"TinyDock"
#define OLD_MSG_CLASS L"TinyDock.Msg"

/* Close a still-running TinyDock so the two don't fight over the taskbar. */
static void StopOldInstance(void)
{
    HWND old = FindWindowW(OLD_MSG_CLASS, NULL);
    if (old)
        SendMessageTimeoutW(old, WM_COMMAND, ID_MENU_EXIT, 0, SMTO_ABORTIFHUNG, 3000, NULL);
}

/* Carry over TinyDock.ini and the "start when I sign in" entry. */
static void MigrateOldSettings(void)
{
    HKEY k;

    if (GetFileAttributesW(g_iniPath) == INVALID_FILE_ATTRIBUTES) {
        wchar_t oldIni[MAX_PATH];
        wchar_t *slash;
        wcscpy(oldIni, g_iniPath);
        slash = wcsrchr(oldIni, L'\\');
        if (slash && (size_t)(slash - oldIni) + 1 + wcslen(OLD_NAME L".ini") < MAX_PATH) {
            wcscpy(slash + 1, OLD_NAME L".ini");
            CopyFileW(oldIni, g_iniPath, TRUE);
        }
    }

    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &k) ==
        ERROR_SUCCESS) {
        BOOL had = RegQueryValueExW(k, OLD_NAME, NULL, NULL, NULL, NULL) == ERROR_SUCCESS;
        if (had) RegDeleteValueW(k, OLD_NAME);
        RegCloseKey(k);
        if (had) SetStartup(TRUE);    /* same choice, new name and path */
    }
}

/* ------------------------------------------------------------------ */
/* Entry point                                                          */
/* ------------------------------------------------------------------ */

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmd, int show)
{
    WNDCLASSEXW wc;
    HANDLE mutex;
    MSG msg;
    BOOL hadIni;
    INITCOMMONCONTROLSEX icc;

    (void)hPrev; (void)show;
    g_hInst = hInst;

    /* "IziDock.exe /reset": stop a running instance and restore the taskbar. */
    if (cmd && wcsstr(cmd, L"/reset")) {
        HWND running = FindWindowW(MSG_CLASS, NULL);
        if (running)
            SendMessageTimeoutW(running, WM_COMMAND, ID_MENU_EXIT, 0, SMTO_ABORTIFHUNG, 3000, NULL);
        StopOldInstance();
        ResetTaskbarShapes();
        g_baseOn = TRUE;              /* make RestoreLook undo the clear base too */
        RestoreLook();
        return 0;
    }

    /* Single instance: a second launch just opens the settings window. */
    mutex = CreateMutexW(NULL, TRUE, MUTEX_NAME);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND running = FindWindowW(MSG_CLASS, NULL);
        if (running) {
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(running, WM_APP_SHOWSETTINGS, 0, 0);
        }
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    icc.dwSize = sizeof icc;
    icc.dwICC  = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);

    BuildIniPath();
    if (cmd && wcsstr(cmd, L"/log")) {
        wchar_t logPath[MAX_PATH];
        wchar_t *dot;
        wcscpy(logPath, g_iniPath);
        dot = wcsrchr(logPath, L'.');
        if (dot) wcscpy(dot, L".log");
        g_log = _wfopen(logPath, L"w");
        LogF("IziDock log started");
    }
    StopOldInstance();
    MigrateOldSettings();
    RepairStartupPath();
    hadIni = LoadSettings();
    if (!hadIni) SaveSettings();

    memset(&wc, 0, sizeof wc);
    wc.cbSize        = sizeof wc;
    wc.lpfnWndProc   = MsgProc;
    wc.hInstance     = hInst;
    wc.lpszClassName = MSG_CLASS;
    RegisterClassExW(&wc);

    memset(&wc, 0, sizeof wc);
    wc.cbSize        = sizeof wc;
    wc.lpfnWndProc   = SettingsProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon         = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = SETTINGS_CLASS;
    RegisterClassExW(&wc);

    /* A hidden top-level window (not message-only) so it receives
       the TaskbarCreated broadcast when Explorer restarts. */
    g_hMsg = CreateWindowExW(WS_EX_TOOLWINDOW, MSG_CLASS, APP_NAME, WS_POPUP,
                             0, 0, 0, 0, NULL, NULL, hInst, NULL);
    if (!g_hMsg) return 1;
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_msgShellHook      = RegisterWindowMessageW(L"SHELLHOOK");
    g_msgTapReady       = RegisterWindowMessageW(L"IziTap.Ready");
    RegisterShellHook(FALSE);
    SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE, NULL, WinShowHide, 0, 0,
                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    SetWinEventHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED, NULL, WinShowHide, 0, 0,
                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    HookTaskbarReorder();

    InitUIA();
    UpdateTrayIcon();
    ApplyAutoHide();

    /* Start the timers first: the first layout may speed them up (e.g. for
       the shrink-in), and starting them afterwards would undo that. */
    SetTimer(g_hMsg, TIMER_TICK, g_tickMs, NULL);
    SetTimer(g_hMsg, TIMER_LAYOUT, g_layoutMs, NULL);
    RefreshLayout(TRUE);
    UpdateLook();

    if (!hadIni || (cmd && wcsstr(cmd, L"/settings")))
        OpenSettings();

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (g_hSettings && IsDialogMessageW(g_hSettings, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    FreeUIA();
    CoUninitialize();
    if (g_log) { LogF("exit"); fclose(g_log); g_log = NULL; }
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    return 0;
}

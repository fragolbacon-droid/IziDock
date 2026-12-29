/* IziTap: IziDock's helper inside Explorer, for the built-in transparency.

   IziDock loads it into Explorer through Windows' XAML diagnostics interface (the
   mechanism Visual Studio's Live Visual Tree uses). It finds each taskbar's
   background ("BackgroundFill", an AcrylicBrush, and "BackgroundStroke", the thin
   border line) and, on IziDock's request:
     - turns the brush's tint off, leaving Windows' plain blur,
     - fades that blur layer: 100 = full blur, 0 = gone (IziDock makes the window
       itself clear underneath, so 0 is fully see-through),
     - stretches the thin border line over the whole background and fills it with
       a flat colour at the chosen opacity: an even colour sheet over the blur,
     - or puts everything back as Windows had it.
   IziDock talks to it through a message-only window, class "IziTap.Msg":
     PostMessage(w, WM_APP + 1, percent 0..100, 0)   set the blur
     PostMessage(w, WM_APP + 1, 0xFFFF, 0)           restore Windows' look
     PostMessage(w, WM_APP + 2, 0x00RRGGBB, 0..100)  tint colour and strength
     PostMessage(w, WM_APP + 4, 1, 0)                write iztap.log (IziDock /log)
   Written from scratch in C; no code from other projects.

   Build (w64devkit):
     gcc -O2 -s -shared -o IziTap.dll iztap.c -lole32 -loleaut32 -luuid
*/
#define COBJMACROS
#include <windows.h>
#include <ocidl.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <initguid.h>
#include <xamlom.h>

/* {6E3A1C52-7B0E-4E8B-9F3A-1D2C5B7A9E41} our class id, shared with the injector */
DEFINE_GUID(CLSID_IziTap, 0x6e3a1c52, 0x7b0e, 0x4e8b, 0x9f, 0x3a, 0x1d, 0x2c, 0x5b, 0x7a, 0x9e, 0x41);

static HMODULE              g_self;
static IXamlDiagnostics    *g_diag;
static IVisualTreeService3 *g_tree;
static wchar_t              g_log[MAX_PATH];

/* The log is only written when IziDock runs with /log (it says so with WM_APP + 4);
   until then the lines are kept in memory, so the start is still in the file then.
   Each time, the file starts fresh. */
static int  g_logOn;
static char g_logBuf[16384];
static int  g_logLen;

static void Log(const char *fmt, ...)
{
    char line[512];
    int n;
    va_list ap;
    SYSTEMTIME t;
    if (!g_log[0]) return;
    GetLocalTime(&t);
    n = snprintf(line, sizeof line, "%02d:%02d:%02d  ", t.wHour, t.wMinute, t.wSecond);
    va_start(ap, fmt); n += vsnprintf(line + n, sizeof line - n - 2, fmt, ap); va_end(ap);
    if (n > (int)sizeof line - 2) n = sizeof line - 2;
    line[n++] = '\n'; line[n] = 0;
    if (g_logOn) {
        FILE *f = _wfopen(g_log, L"a");
        if (f) { fputs(line, f); fclose(f); }
    } else if (g_logLen + n < (int)sizeof g_logBuf) {
        memcpy(g_logBuf + g_logLen, line, n);
        g_logLen += n;
    }
}

static void StartLogFile(void)
{
    FILE *f;
    if (g_logOn || !g_log[0]) return;
    f = _wfopen(g_log, L"w");
    if (!f) return;
    fwrite(g_logBuf, 1, g_logLen, f);
    fclose(f);
    g_logOn = 1;
}

/* ---- handles of the taskbar background parents we have seen ------------- */
#define MAXBG 512
static InstanceHandle g_bg[MAXBG];
static int g_nbg;

static int IsBackgroundParent(InstanceHandle h)
{
    int i;
    for (i = 0; i < g_nbg; i++) if (g_bg[i] == h) return 1;
    return 0;
}

/* ---- reading and setting properties through the diagnostics service ----
   (no need to know the XAML objects' own interfaces) */
typedef struct {
    unsigned int nsrc, nval;
    PropertyChainSource *src;
    PropertyChainValue *val;
} Props;

static int GetProps(InstanceHandle h, Props *p)
{
    HRESULT hr;
    memset(p, 0, sizeof *p);
    hr = IVisualTreeService3_GetPropertyValuesChain(g_tree, h, &p->nsrc, &p->src, &p->nval, &p->val);
    if (FAILED(hr)) { Log("GetPropertyValuesChain(%llx) failed 0x%08lX", (unsigned long long)h, hr); return 0; }
    return 1;
}

static void FreeProps(Props *p)
{
    unsigned int i;
    for (i = 0; i < p->nval; i++) {
        PropertyChainValue *v = &p->val[i];
        SysFreeString(v->Type); SysFreeString(v->DeclaringType); SysFreeString(v->ValueType);
        SysFreeString(v->ItemType); SysFreeString(v->Value); SysFreeString(v->PropertyName);
    }
    for (i = 0; i < p->nsrc; i++) { SysFreeString(p->src[i].TargetType); SysFreeString(p->src[i].Name); }
    CoTaskMemFree(p->src); CoTaskMemFree(p->val);
}

/* The value that is in effect (not overridden by a higher source). */
static PropertyChainValue *FindProp(Props *p, const wchar_t *name)
{
    unsigned int i;
    PropertyChainValue *any = NULL;
    for (i = 0; i < p->nval; i++)
        if (p->val[i].PropertyName && !lstrcmpW(p->val[i].PropertyName, name)) {
            if (!p->val[i].Overridden) return &p->val[i];
            if (!any) any = &p->val[i];
        }
    return any;
}

static int ReadText(InstanceHandle el, const wchar_t *prop, wchar_t *out, int n)
{
    Props p;
    PropertyChainValue *pv;
    int ok = 0;
    if (!GetProps(el, &p)) return 0;
    pv = FindProp(&p, prop);
    if (pv && pv->Value && pv->Value[0]) { lstrcpynW(out, pv->Value, n); ok = 1; }
    FreeProps(&p);
    return ok;
}

/* Follow an object-valued property (like a shape's Fill) to the object's handle. */
static InstanceHandle ObjectProp(InstanceHandle el, const wchar_t *prop)
{
    Props p;
    PropertyChainValue *pv;
    InstanceHandle h = 0;
    if (!GetProps(el, &p)) return 0;
    pv = FindProp(&p, prop);
    if (pv && (pv->MetadataBits & IsValueHandle) && pv->Value) h = (InstanceHandle)_wcstoui64(pv->Value, NULL, 10);
    Log("%ls of %llx: %ls [%ls] -> %llx", prop, (unsigned long long)el, pv && pv->Value ? pv->Value : L"(none)",
        pv && pv->ValueType ? pv->ValueType : L"", (unsigned long long)h);
    FreeProps(&p);
    return h;
}

/* Where a property sits on an object (looked up once, then reused: reading the
   whole property list is slow). */
static unsigned int PropIndex(InstanceHandle el, const wchar_t *prop)
{
    Props p;
    PropertyChainValue *pv;
    unsigned int idx;
    if (!el || !GetProps(el, &p)) return (unsigned int)-1;
    pv = FindProp(&p, prop);
    idx = pv ? pv->Index : (unsigned int)-1;
    FreeProps(&p);
    if (idx == (unsigned int)-1) Log("%ls: no such property on %llx", prop, (unsigned long long)el);
    return idx;
}

static int SetAt(InstanceHandle el, unsigned int idx, const wchar_t *typeName, const wchar_t *value)
{
    InstanceHandle obj = 0;
    HRESULT hr;
    BSTR type, text;
    if (!el || idx == (unsigned int)-1) return 0;
    type = SysAllocString(typeName);
    text = SysAllocString(value);
    hr = IVisualTreeService3_CreateInstance(g_tree, type, text, &obj);
    SysFreeString(type); SysFreeString(text);
    if (SUCCEEDED(hr)) hr = IVisualTreeService3_SetProperty(g_tree, el, obj, idx);
    if (FAILED(hr)) Log("set %ls on %llx failed (0x%08lX)", value, (unsigned long long)el, hr);
    return SUCCEEDED(hr);
}

static int SetNumAt(InstanceHandle el, unsigned int idx, double v)
{
    wchar_t buf[32];
    swprintf(buf, 32, L"%.4f", v);
    return SetAt(el, idx, L"Windows.Foundation.Double", buf);
}

static int ReadNumber(InstanceHandle el, const wchar_t *prop, double *out)
{
    Props p;
    PropertyChainValue *pv;
    int ok = 0;
    if (!GetProps(el, &p)) return 0;
    pv = FindProp(&p, prop);
    if (pv && pv->Value && pv->Value[0]) { *out = _wtof(pv->Value); ok = 1; }
    FreeProps(&p);
    return ok;
}

/* ---- the taskbars we know (one per monitor) ----------------------------- */
#define MAXTB 8
typedef struct {
    InstanceHandle parent, fill, brush, stroke;
    double tint, lum;                /* Windows' own tint values, to put back */
    wchar_t color[16];
    int haveIdx;
    unsigned int iColor, iTint, iLum, iFill, iStroke;
    /* the colour sheet (made from the border line) */
    unsigned int iSFill, iSHeight, iSVAlign, iSHAlign, iSMinH, iSMinW;

    InstanceHandle strokeBrush;      /* Windows' own brush of the line, to put back */
    wchar_t strokeHeight[24], strokeVAlign[24];
    int sheetOn, sheetPrep;
    wchar_t lastSheet[16];
    double lastF, lastTint, lastLum, lastStroke;   /* what we last set (-1 = unknown) */
    wchar_t lastColor[16];
    int haveOrig;
} Bar;
static Bar  g_bars[MAXTB];
static int  g_nbars;
static int  g_pct = -1;              /* blur 0..100 asked by IziDock; -1 = leave Windows' look */
static DWORD g_tintRgb;              /* 0x00RRGGBB */
static int  g_tintPct;               /* 0 = no tint */
static HWND g_msgWnd;

static Bar *BarFor(InstanceHandle parent)
{
    int i;
    for (i = 0; i < g_nbars; i++) if (g_bars[i].parent == parent) return &g_bars[i];
    if (g_nbars == MAXTB) return NULL;
    memset(&g_bars[g_nbars], 0, sizeof(Bar));
    g_bars[g_nbars].parent = parent;
    g_bars[g_nbars].lastF = g_bars[g_nbars].lastTint = g_bars[g_nbars].lastLum = g_bars[g_nbars].lastStroke = -1;
    return &g_bars[g_nbars++];
}

static void Indexes(Bar *b)
{
    if (b->haveIdx || !b->brush || !b->fill) return;
    b->iColor  = PropIndex(b->brush, L"TintColor");
    b->iTint   = PropIndex(b->brush, L"TintOpacity");
    b->iLum    = PropIndex(b->brush, L"TintLuminosityOpacity");
    b->iFill   = PropIndex(b->fill, L"Opacity");
    b->iStroke = b->stroke ? PropIndex(b->stroke, L"Opacity") : (unsigned int)-1;
    b->haveIdx = 1;
}

static const wchar_t *VAlignName(const wchar_t *v)
{
    static const wchar_t *names[] = { L"Top", L"Center", L"Bottom", L"Stretch" };
    int n = _wtoi(v);
    if (v[0] >= L'0' && v[0] <= L'9' && n >= 0 && n <= 3) return names[n];
    return v;
}

/* Learn the border line's own settings once, so they can be put back. */
static void SheetPrepare(Bar *b)
{
    if (!b->stroke || b->sheetPrep) return;
    b->sheetPrep = 1;
    b->iSFill   = PropIndex(b->stroke, L"Fill");
    b->iSHeight = PropIndex(b->stroke, L"Height");
    b->iSVAlign = PropIndex(b->stroke, L"VerticalAlignment");
    b->iSHAlign = PropIndex(b->stroke, L"HorizontalAlignment");
    b->iSMinH   = PropIndex(b->stroke, L"MinHeight");
    b->iSMinW   = PropIndex(b->stroke, L"MinWidth");

    b->strokeBrush = ObjectProp(b->stroke, L"Fill");
    if (!ReadText(b->stroke, L"Height", b->strokeHeight, 24)) lstrcpyW(b->strokeHeight, L"NaN");
    if (!ReadText(b->stroke, L"VerticalAlignment", b->strokeVAlign, 24)) lstrcpyW(b->strokeVAlign, L"0");
    Log("Border line: height %ls, alignment %ls", b->strokeHeight, VAlignName(b->strokeVAlign));
}

/* The border line becomes a full-size sheet of colour #AARRGGBB. */
static void SheetSet(Bar *b, const wchar_t *argb)
{
    SheetPrepare(b);
    if (!b->stroke || b->iSFill == (unsigned int)-1) return;
    if (!b->sheetOn) {
        /* Windows' own layout pins the line to the taskbar's inner edge in every
           position (top, bottom, left, right) and overrides our alignment, where a
           size of "Auto" means 0 px. So give it a minimum of 400 px both ways:
           a minimum only ever grows it, so a horizontal taskbar gets the full
           height, a vertical one the full width, and what sticks out past the
           taskbar is cut off by its window. */
        SetAt(b->stroke, b->iSHeight, L"Windows.Foundation.Double", L"NaN");
        SetAt(b->stroke, b->iSMinH, L"Windows.Foundation.Double", L"400");
        SetAt(b->stroke, b->iSMinW, L"Windows.Foundation.Double", L"400");
        SetAt(b->stroke, b->iSVAlign, L"Windows.UI.Xaml.VerticalAlignment", L"Stretch");
        SetAt(b->stroke, b->iSHAlign, L"Windows.UI.Xaml.HorizontalAlignment", L"Stretch");
        b->sheetOn = 1;
        b->lastSheet[0] = 0;
        Log("Colour sheet on");
    }
    if (!lstrcmpW(b->lastSheet, argb)) return;
    if (SetAt(b->stroke, b->iSFill, L"Windows.UI.Xaml.Media.SolidColorBrush", argb))
        lstrcpynW(b->lastSheet, argb, 16);
}

static void SheetOff(Bar *b)
{
    if (!b->sheetOn) return;
    SetAt(b->stroke, b->iSHeight, L"Windows.Foundation.Double", b->strokeHeight);
    SetAt(b->stroke, b->iSMinH, L"Windows.Foundation.Double", L"0");
    SetAt(b->stroke, b->iSMinW, L"Windows.Foundation.Double", L"0");
    SetAt(b->stroke, b->iSVAlign, L"Windows.UI.Xaml.VerticalAlignment", VAlignName(b->strokeVAlign));
    if (b->strokeBrush)
        IVisualTreeService3_SetProperty(g_tree, b->stroke, b->strokeBrush, b->iSFill);

    b->sheetOn = 0;
    b->lastSheet[0] = 0;
    Log("Colour sheet off");
}

/* Set only what changed since last time. */
static void PutNum(InstanceHandle el, unsigned int idx, double *last, double v)
{
    if (*last >= 0 && fabs(*last - v) < 0.0005) return;
    if (SetNumAt(el, idx, v)) *last = v;
}

static void PutColor(Bar *b, const wchar_t *c)
{
    if (b->lastColor[0] && !lstrcmpW(b->lastColor, c)) return;
    if (SetAt(b->brush, b->iColor, L"Windows.UI.Color", c)) lstrcpynW(b->lastColor, c, 16);
}

static void ApplyBar(Bar *b)
{
    if (b->brush && !b->haveOrig) {
        b->haveOrig = ReadNumber(b->brush, L"TintOpacity", &b->tint) &&
                      ReadNumber(b->brush, L"TintLuminosityOpacity", &b->lum) &&
                      ReadText(b->brush, L"TintColor", b->color, 16);
        if (b->haveOrig) Log("Windows' tint: %ls at %g, luminosity %g", b->color, b->tint, b->lum);
    }
    if (b->stroke && b->haveIdx && b->iStroke == (unsigned int)-1)
        b->iStroke = PropIndex(b->stroke, L"Opacity");      /* the border line showed up later */
    Indexes(b);
    if (!b->haveIdx) return;
    if (g_pct < 0) {                                  /* Windows' own look */
        if (b->haveOrig) {
            PutColor(b, b->color);
            PutNum(b->brush, b->iTint, &b->lastTint, b->tint);
            PutNum(b->brush, b->iLum, &b->lastLum, b->lum);
        }
        PutNum(b->fill, b->iFill, &b->lastF, 1.0);
        SheetOff(b);
        if (b->stroke) PutNum(b->stroke, b->iStroke, &b->lastStroke, 1.0);
    } else {
        /* Three layers: clear base (IziDock), blur (Windows' acrylic, no tint of
           its own, shown as much as the Blur slider says), and on top a flat
           colour sheet with the Tint slider as its opacity, even over every pixel. */
        double blur = g_pct / 100.0;
        wchar_t argb[16];
        unsigned a = (unsigned)(g_tintPct * 255 / 100);
        PutNum(b->brush, b->iTint, &b->lastTint, 0.0);
        PutNum(b->brush, b->iLum, &b->lastLum, 0.0);
        PutNum(b->fill, b->iFill, &b->lastF, blur);
        swprintf(argb, 16, L"#%02X%06lX", a, (unsigned long)(g_tintRgb & 0xFFFFFF));
        SheetSet(b, argb);
        if (b->stroke) PutNum(b->stroke, b->iStroke, &b->lastStroke, 1.0);
    }
}

/* Slider drags send bursts: remember the newest values and draw once. */
static int g_applyQueued;

static void QueueApply(HWND h)
{
    if (g_applyQueued) return;
    g_applyQueued = 1;
    PostMessageW(h, WM_APP + 3, 0, 0);
}

static LRESULT CALLBACK MsgProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_APP + 1) {
        int old = g_pct;
        g_pct = (wp == 0xFFFF) ? -1 : (int)(wp > 100 ? 100 : wp);
        if ((g_pct < 0) != (old < 0)) Log("IziDock asks: %s", g_pct < 0 ? "Windows' look" : "IziDock's look");
        QueueApply(h);
        return 1;
    }
    if (m == WM_APP + 2) {
        g_tintRgb = (DWORD)wp & 0xFFFFFF;
        g_tintPct = lp < 0 ? 0 : (lp > 100 ? 100 : (int)lp);
        QueueApply(h);
        return 1;
    }
    if (m == WM_APP + 4) {
        if (wp) StartLogFile();
        return 1;
    }
    if (m == WM_APP + 3) {
        int i;
        g_applyQueued = 0;
        for (i = 0; i < g_nbars; i++) ApplyBar(&g_bars[i]);
        return 1;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* Made on Explorer's XAML thread (from the tree callback), so our property
   changes always happen on the thread that owns the taskbar. */
static void MakeMsgWindow(void)
{
    WNDCLASSW wc;
    if (g_msgWnd) return;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = MsgProc;
    wc.hInstance = g_self;
    wc.lpszClassName = L"IziTap.Msg";
    RegisterClassW(&wc);
    g_msgWnd = CreateWindowW(L"IziTap.Msg", L"IziTap", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, g_self, NULL);
    Log("Message window %s", g_msgWnd ? "ready" : "failed");
    {   /* tell IziDock right away, so it sends its settings without waiting */
        HWND dock = FindWindowW(L"IziDock.Msg", NULL);
        if (dock) PostMessageW(dock, RegisterWindowMessageW(L"IziTap.Ready"), 0, 0);
    }
}

/* ---- the visual tree callback ------------------------------------------- */
static HRESULT STDMETHODCALLTYPE Cb_QI(IVisualTreeServiceCallback2 *t, REFIID riid, void **pv)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IVisualTreeServiceCallback) ||
        IsEqualIID(riid, &IID_IVisualTreeServiceCallback2)) {
        *pv = t; return S_OK;
    }
    *pv = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE Cb_AddRef(IVisualTreeServiceCallback2 *t) { (void)t; return 2; }
static ULONG STDMETHODCALLTYPE Cb_Release(IVisualTreeServiceCallback2 *t) { (void)t; return 1; }

static HRESULT STDMETHODCALLTYPE Cb_OnVisualTreeChange(IVisualTreeServiceCallback2 *t,
    ParentChildRelation rel, VisualElement el, VisualMutationType mut)
{
    (void)t;
    MakeMsgWindow();
    if (mut == Remove) {                         /* a taskbar went away (monitor, restart) */
        int i;
        for (i = 0; i < g_nbars; i++)
            if (g_bars[i].fill == el.Handle || g_bars[i].parent == el.Handle) {
                g_bars[i] = g_bars[--g_nbars];
                break;
            }
        return S_OK;
    }
    if (mut != Add) return S_OK;
    /* Everything under a Taskbar.TaskbarBackground counts as part of it. */
    if ((el.Type && !lstrcmpW(el.Type, L"Taskbar.TaskbarBackground")) || IsBackgroundParent(rel.Parent)) {
        if (g_nbg < MAXBG && !IsBackgroundParent(el.Handle)) g_bg[g_nbg++] = el.Handle;
    }
    if (el.Name && el.Type && !lstrcmpW(el.Type, L"Windows.UI.Xaml.Shapes.Rectangle") && IsBackgroundParent(rel.Parent)) {
        Bar *b = BarFor(rel.Parent);
        if (!b) return S_OK;
        if (!lstrcmpW(el.Name, L"BackgroundFill")) {
            b->fill = el.Handle;
            b->brush = ObjectProp(el.Handle, L"Fill");
            Log("Taskbar background found (%d so far)", g_nbars);
            ApplyBar(b);
        } else if (!lstrcmpW(el.Name, L"BackgroundStroke")) {
            b->stroke = el.Handle;
            ApplyBar(b);
        }
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Cb_OnElementStateChanged(IVisualTreeServiceCallback2 *t,
    InstanceHandle el, VisualElementState st, LPCWSTR ctx)
{
    (void)t; (void)el; (void)st; (void)ctx;
    return S_OK;
}

static IVisualTreeServiceCallback2Vtbl g_cbVtbl = {
    Cb_QI, Cb_AddRef, Cb_Release, Cb_OnVisualTreeChange, Cb_OnElementStateChanged
};
static IVisualTreeServiceCallback2 g_cb = { &g_cbVtbl };

/* Advise must not run on the thread that called SetSite (it would wait on itself). */
static DWORD WINAPI AdviseThread(LPVOID p)
{
    HRESULT hr;
    (void)p;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    hr = IVisualTreeService3_AdviseVisualTreeChange(g_tree, (IVisualTreeServiceCallback *)&g_cb);
    Log("AdviseVisualTreeChange: 0x%08lX", hr);
    CoUninitialize();
    return 0;
}

/* ---- the object Windows creates in Explorer: IObjectWithSite ------------ */
static HRESULT STDMETHODCALLTYPE Tap_QI(IObjectWithSite *t, REFIID riid, void **pv)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IObjectWithSite)) { *pv = t; return S_OK; }
    *pv = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE Tap_AddRef(IObjectWithSite *t) { (void)t; return 2; }
static ULONG STDMETHODCALLTYPE Tap_Release(IObjectWithSite *t) { (void)t; return 1; }

static HRESULT STDMETHODCALLTYPE Tap_SetSite(IObjectWithSite *t, IUnknown *site)
{
    HANDLE th;
    (void)t;
    if (!site) return S_OK;
    if (g_tree) return S_OK;                     /* already running */
    if (FAILED(IUnknown_QueryInterface(site, &IID_IXamlDiagnostics, (void **)&g_diag)) ||
        FAILED(IUnknown_QueryInterface(site, &IID_IVisualTreeService3, (void **)&g_tree))) {
        Log("Site lacks the XAML diagnostics interfaces");
        return E_FAIL;
    }
    Log("Loaded into Explorer (pid %lu)", GetCurrentProcessId());
    th = CreateThread(NULL, 0, AdviseThread, NULL, 0, NULL);
    if (th) CloseHandle(th);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE Tap_GetSite(IObjectWithSite *t, REFIID riid, void **pv)
{
    (void)t;
    if (!g_diag) { *pv = NULL; return E_FAIL; }
    return IXamlDiagnostics_QueryInterface(g_diag, riid, pv);
}
static IObjectWithSiteVtbl g_tapVtbl = { Tap_QI, Tap_AddRef, Tap_Release, Tap_SetSite, Tap_GetSite };
static IObjectWithSite g_tap = { &g_tapVtbl };

/* ---- class factory -------------------------------------------------------- */
static HRESULT STDMETHODCALLTYPE Cf_QI(IClassFactory *t, REFIID riid, void **pv)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IClassFactory)) { *pv = t; return S_OK; }
    *pv = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE Cf_AddRef(IClassFactory *t) { (void)t; return 2; }
static ULONG STDMETHODCALLTYPE Cf_Release(IClassFactory *t) { (void)t; return 1; }
static HRESULT STDMETHODCALLTYPE Cf_CreateInstance(IClassFactory *t, IUnknown *outer, REFIID riid, void **pv)
{
    (void)t;
    if (outer) return CLASS_E_NOAGGREGATION;
    return Tap_QI(&g_tap, riid, pv);
}
static HRESULT STDMETHODCALLTYPE Cf_LockServer(IClassFactory *t, BOOL lock) { (void)t; (void)lock; return S_OK; }
static IClassFactoryVtbl g_cfVtbl = { Cf_QI, Cf_AddRef, Cf_Release, Cf_CreateInstance, Cf_LockServer };
static IClassFactory g_cf = { &g_cfVtbl };

HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void **pv)
{
    if (!IsEqualCLSID(clsid, &CLSID_IziTap)) { *pv = NULL; return CLASS_E_CLASSNOTAVAILABLE; }
    return Cf_QI(&g_cf, riid, pv);
}

HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }   /* stay loaded */

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID res)
{
    (void)res;
    if (reason == DLL_PROCESS_ATTACH) {
        wchar_t *s;
        g_self = inst;
        DisableThreadLibraryCalls(inst);
        GetModuleFileNameW(inst, g_log, MAX_PATH);
        s = wcsrchr(g_log, L'\\');
        if (s) lstrcpyW(s + 1, L"iztap.log"); else g_log[0] = 0;
    }
    return TRUE;
}

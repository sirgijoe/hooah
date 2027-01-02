/* hua_a11y.h: what a program says about the controls it draws, for screen readers (included by hua_rt.c only, after the
   window backends). u.control(role, name, value, state, x, y, w, h) adds to a pending list of the target window,
   u.controls_done() replaces that window's list with it. The list is served by UI Automation (Windows), NSAccessibility
   (macOS) or AT-SPI over D-Bus (Linux); under ui.fake it is only read back by u.fake_controls(). Screen readers can read
   the controls; they cannot press or change them. */

static const char* const a11y_roles[] = { "button", "checkbox", "radio", "textbox", "label", "link", "slider", "progress",
                                          "item", "tab", "menuitem", "group", "image" };
enum { AR_BUTTON, AR_CHECKBOX, AR_RADIO, AR_TEXTBOX, AR_LABEL, AR_LINK, AR_SLIDER, AR_PROGRESS, AR_ITEM, AR_TAB,
       AR_MENUITEM, AR_GROUP, AR_IMAGE, AR_COUNT };
static const char* const a11y_states[] = { "focused", "checked", "selected", "disabled" };
enum { AS_FOCUSED = 1, AS_CHECKED = 2, AS_SELECTED = 4, AS_DISABLED = 8 };

typedef struct { int role, state, x, y, w, h; char* name; char* value; } A11yCtl;
struct A11yWin {
    struct A11yWin* next;
    int id;                     /* of the window, 0 = the main one */
    A11yCtl *v, *pv;            /* published, pending */
    int n, pn, pcap;
};

/* with the lock held on Windows */
static A11yWin* a11y_find(int id) {
    for (A11yWin* a = g_a11y; a; a = a->next) if (a->id == id) return a;
    return NULL;
}
static void a11y_free(A11yCtl* v, int n) {
    for (int i = 0; i < n; i++) { free(v[i].name); free(v[i].value); }
    free(v);
}
static void a11y_drop(int id) {
    px_lock();
    A11yWin** at = &g_a11y;
    while (*at) {
        A11yWin* a = *at;
        if (id >= 0 && a->id != id) { at = &a->next; continue; }
        *at = a->next;
        a11y_free(a->v, a->n);
        a11y_free(a->pv, a->pn);
        free(a);
    }
    px_unlock();
}
static int a11y_focus(const A11yCtl* v, int n) {
    for (int i = 0; i < n; i++) if (v[i].state & AS_FOCUSED) return i;
    return -1;
}
/* the controls were added, taken away or changed their kind */
static bool a11y_reshaped(const A11yCtl* a, int an, const A11yCtl* b, int bn) {
    if (an != bn) return true;
    for (int i = 0; i < an; i++) if (a[i].role != b[i].role) return true;
    return false;
}

/* what each backend does when a real window's list was replaced */
static void a11y_publish(int id, const A11yCtl* old, int on);

/* ---------------------------------------------------------------- the calls */
static int a11y_role_of(HuaVal v) {
    const char* s = v.tag == HUA_TEXT && v.as.t ? v.as.t : "";
    for (int i = 0; i < AR_COUNT; i++) if (strcmp(s, a11y_roles[i]) == 0) return i;
    hua_fault("R814", "control: the role is one of button, checkbox, radio, textbox, label, link, slider, progress, item, tab, menuitem, group, image");
    return 0;
}
static int a11y_state_of(HuaVal v) {
    const char* s = v.tag == HUA_TEXT && v.as.t ? v.as.t : "";
    int out = 0;
    while (*s) {
        size_t n = strcspn(s, " ");
        int bit = 0;
        for (int i = 0; i < 4; i++) if (n == strlen(a11y_states[i]) && memcmp(s, a11y_states[i], n) == 0) bit = 1 << i;
        if (n && !bit) hua_fault("R814", "control: the state is \"\" or words from focused, checked, selected, disabled with a space between");
        out |= bit;
        s += n;
        if (*s) s++;
    }
    return out;
}
/* malloc, not xmalloc: a11y_free uses free, and an example that faults would free it again from its own list */
static char* a11y_dup(HuaVal v) {
    const char* s = v.tag == HUA_TEXT && v.as.t ? v.as.t : "";
    size_t n = strlen(s) + 1;
    char* d = (char*)malloc(n);
    if (!d) hua_fault("R809", "out of memory");
    memcpy(d, s, n);
    return d;
}
static int a11y_int(int64_t v) { return v < -1000000 ? -1000000 : v > 1000000 ? 1000000 : (int)v; }

void hua_ui_control(HuaVal role, HuaVal name, HuaVal value, HuaVal state, int64_t x, int64_t y, int64_t w, int64_t h) {
    A11yCtl c = { a11y_role_of(role), a11y_state_of(state), a11y_int(x), a11y_int(y), a11y_int(w), a11y_int(h), NULL, NULL };
    px_lock();
    A11yWin* a = a11y_find(g_px_tgt);
    if (!a) {
        a = (A11yWin*)calloc(1, sizeof(*a));
        if (a) { a->id = g_px_tgt; a->next = g_a11y; g_a11y = a; }
    }
    if (a && a->pn == a->pcap) {
        int cap = a->pcap ? a->pcap * 2 : 16;
        A11yCtl* more = cap <= 4096 ? (A11yCtl*)realloc(a->pv, (size_t)cap * sizeof(c)) : NULL;
        if (more) { a->pv = more; a->pcap = cap; }
    }
    if (a && a->pn < a->pcap) {          /* past 4096 controls in one window the rest are left out */
        c.name = a11y_dup(name);
        c.value = a11y_dup(value);
        a->pv[a->pn++] = c;
    }
    px_unlock();
}

void hua_ui_controls_done(void) {
    px_lock();
    A11yWin* a = a11y_find(g_px_tgt);
    if (!a) { px_unlock(); return; }
    A11yCtl* old = a->v;
    int on = a->n, focus = a11y_focus(a->pv, a->pn);
    for (int i = focus + 1; focus >= 0 && i < a->pn; i++) a->pv[i].state &= ~AS_FOCUSED;
    a->v = a->pv; a->n = a->pn;
    a->pv = NULL; a->pn = a->pcap = 0;
    px_unlock();
    if (!g_px_fake) a11y_publish(g_px_tgt, old, on);
    a11y_free(old, on);
}

HuaVal hua_ui_fake_controls(void) {
    HuaVal l = hua_list_new();
    A11yWin* a = g_px_fake ? a11y_find(g_px_tgt) : NULL;
    for (int i = 0; a && i < a->n; i++) {
        const A11yCtl* c = &a->v[i];
        char states[48] = "";
        for (int k = 0; k < 4; k++) if (c->state & (1 << k)) { if (states[0]) strcat(states, " "); strcat(states, a11y_states[k]); }
        size_t cap = strlen(c->name) + strlen(c->value) + 160;
        char* line = (char*)xmalloc(cap);
        snprintf(line, cap, "%s|%s|%s|%s|%d,%d,%d,%d", a11y_roles[c->role], c->name, c->value, states, c->x, c->y, c->w, c->h);
        hua_list_add(&l, hua_text(line));
        xfree(line);
    }
    return l;
}

void hua_ui_on_control(HuaVal ui, HuaVal role, HuaVal name, HuaVal value, HuaVal state, int64_t x, int64_t y, int64_t w, int64_t h) {
    px_use(ui); hua_ui_control(role, name, value, state, x, y, w, h);
}
void hua_ui_on_controls_done(HuaVal ui) { px_use(ui); hua_ui_controls_done(); }
HuaVal hua_ui_on_fake_controls(HuaVal ui) { px_use(ui); return hua_ui_fake_controls(); }

#ifdef _WIN32
/* ---------------------------------------------------------------- Windows: UI Automation
   One provider object for the window (the root) and one for each control (idx). Every call looks the control up again, so
   an object that outlives its control only reports that it is gone. uiautomationcore.dll and oleaut32.dll are loaded at
   run time: nothing is added to the link. */
#include <uiautomationcore.h>

#define UA_GONE ((HRESULT)0x80040201L)          /* UIA_E_ELEMENTNOTAVAILABLE */
#define UA_NOT_NOW ((HRESULT)0x80131509L)       /* UIA_E_INVALIDOPERATION */
static const GUID ua_IUnknown  = { 0x00000000, 0x0000, 0x0000, { 0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46 } };
static const GUID ua_ISimple   = { 0xd6dd68d1, 0x86fd, 0x4332, { 0x86,0x66,0x9a,0xbe,0xde,0xa2,0xd2,0x4c } };
static const GUID ua_IFragment = { 0xf7063da8, 0x8359, 0x439c, { 0x92,0x97,0xbb,0xc5,0x29,0x9a,0x7d,0x87 } };
static const GUID ua_IRoot     = { 0x620ce2a5, 0xab8f, 0x40a9, { 0x86,0xcb,0xde,0x3c,0x75,0x59,0x9b,0x58 } };
static const GUID ua_IValue    = { 0xc7935180, 0x6fb3, 0x4201, { 0xb1,0x74,0x7d,0xf7,0x3a,0xdb,0xf6,0x4a } };
static const GUID ua_IToggle   = { 0x56d00bd0, 0xc4f4, 0x433c, { 0xa8,0x36,0x1a,0x52,0xa5,0x7e,0x08,0x92 } };
static const GUID ua_ISelItem  = { 0x2acad808, 0xb2d4, 0x452d, { 0xa4,0x07,0x91,0xff,0x1a,0xd1,0x67,0xb2 } };

static struct {
    bool tried, ok;
    LRESULT (WINAPI *ReturnProvider)(HWND, WPARAM, LPARAM, IRawElementProviderSimple*);
    HRESULT (WINAPI *HostFromHwnd)(HWND, IRawElementProviderSimple**);
    HRESULT (WINAPI *Event)(IRawElementProviderSimple*, int);
    HRESULT (WINAPI *Changed)(IRawElementProviderSimple*, int, VARIANT, VARIANT);
    HRESULT (WINAPI *Reshaped)(IRawElementProviderSimple*, int, int*, int);
    BOOL (WINAPI *Listening)(void);
    BSTR (WINAPI *Bstr)(const wchar_t*);
    SAFEARRAY* (WINAPI *Vector)(VARTYPE, LONG, ULONG);
    HRESULT (WINAPI *Put)(SAFEARRAY*, LONG*, void*);
} UA;
static bool ua_load(void) {
    if (UA.tried) return UA.ok;
    HMODULE u = LoadLibraryW(L"uiautomationcore.dll"), o = LoadLibraryW(L"oleaut32.dll");
    if (u && o) {
        *(FARPROC*)(void*)&UA.ReturnProvider = GetProcAddress(u, "UiaReturnRawElementProvider");
        *(FARPROC*)(void*)&UA.HostFromHwnd = GetProcAddress(u, "UiaHostProviderFromHwnd");
        *(FARPROC*)(void*)&UA.Event = GetProcAddress(u, "UiaRaiseAutomationEvent");
        *(FARPROC*)(void*)&UA.Changed = GetProcAddress(u, "UiaRaiseAutomationPropertyChangedEvent");
        *(FARPROC*)(void*)&UA.Reshaped = GetProcAddress(u, "UiaRaiseStructureChangedEvent");
        *(FARPROC*)(void*)&UA.Listening = GetProcAddress(u, "UiaClientsAreListening");
        *(FARPROC*)(void*)&UA.Bstr = GetProcAddress(o, "SysAllocString");
        *(FARPROC*)(void*)&UA.Vector = GetProcAddress(o, "SafeArrayCreateVector");
        *(FARPROC*)(void*)&UA.Put = GetProcAddress(o, "SafeArrayPutElement");
        UA.ok = UA.ReturnProvider && UA.HostFromHwnd && UA.Event && UA.Changed && UA.Reshaped && UA.Listening && UA.Bstr && UA.Vector && UA.Put;
    }
    UA.tried = true;
    return UA.ok;
}

typedef struct {
    IRawElementProviderSimple simple;
    IRawElementProviderFragment frag;
    IRawElementProviderFragmentRoot root;
    IValueProvider val;
    IToggleProvider tog;
    ISelectionItemProvider sel;
    LONG ref;
    HWND hwnd;
    int idx;                    /* -1 = the window itself */
} UaObj;
#define UA_OF(p, field) ((UaObj*)((char*)(p) - offsetof(UaObj, field)))
static UaObj* ua_new(HWND hwnd, int idx);

static HRESULT ua_query(UaObj* o, REFIID iid, void** out) {
    *out = NULL;
    if (IsEqualGUID(iid, &ua_IUnknown) || IsEqualGUID(iid, &ua_ISimple)) *out = &o->simple;
    else if (IsEqualGUID(iid, &ua_IFragment)) *out = &o->frag;
    else if (IsEqualGUID(iid, &ua_IRoot) && o->idx < 0) *out = &o->root;
    else if (IsEqualGUID(iid, &ua_IValue)) *out = &o->val;
    else if (IsEqualGUID(iid, &ua_IToggle)) *out = &o->tog;
    else if (IsEqualGUID(iid, &ua_ISelItem)) *out = &o->sel;
    if (!*out) return E_NOINTERFACE;
    InterlockedIncrement(&o->ref);
    return S_OK;
}
static ULONG ua_release(UaObj* o) {
    LONG n = InterlockedDecrement(&o->ref);
    if (n == 0) free(o);
    return (ULONG)n;
}
#define UA_UNKNOWN(Iface, field) \
    static HRESULT STDMETHODCALLTYPE ua_##field##_q(Iface* p, REFIID iid, void** out) { return ua_query(UA_OF(p, field), iid, out); } \
    static ULONG STDMETHODCALLTYPE ua_##field##_a(Iface* p) { return (ULONG)InterlockedIncrement(&UA_OF(p, field)->ref); } \
    static ULONG STDMETHODCALLTYPE ua_##field##_r(Iface* p) { return ua_release(UA_OF(p, field)); }
UA_UNKNOWN(IRawElementProviderSimple, simple)
UA_UNKNOWN(IRawElementProviderFragment, frag)
UA_UNKNOWN(IRawElementProviderFragmentRoot, root)
UA_UNKNOWN(IValueProvider, val)
UA_UNKNOWN(IToggleProvider, tog)
UA_UNKNOWN(ISelectionItemProvider, sel)

static int ua_window_id(HWND h) {
    if (h == g_ui_hwnd) return 0;
    for (int i = 1; i < g_wt_n; i++) if (g_wt[i].hw == h) return g_wt[i].id;
    return -1;
}
/* takes the lock and gives the window's list; the caller unlocks in every case */
static A11yWin* ua_list(HWND h) {
    px_lock();
    int id = ua_window_id(h);
    return id < 0 ? NULL : a11y_find(id);
}
static const A11yCtl* ua_ctl(UaObj* o) {
    A11yWin* a = ua_list(o->hwnd);
    return a && o->idx >= 0 && o->idx < a->n ? &a->v[o->idx] : NULL;
}
static void ua_text_variant(VARIANT* out, const char* s) {
    wchar_t* w = ui_utf8_to_wide(s);
    out->vt = VT_BSTR;
    out->bstrVal = UA.Bstr(w);
    xfree(w);
}
static void ua_bool_variant(VARIANT* out, bool b) { out->vt = VT_BOOL; out->boolVal = b ? VARIANT_TRUE : VARIANT_FALSE; }
static void ua_int_variant(VARIANT* out, int v) { out->vt = VT_I4; out->lVal = v; }

static HRESULT STDMETHODCALLTYPE ua_options(IRawElementProviderSimple* p, enum ProviderOptions* out) { (void)p; *out = ProviderOptions_ServerSideProvider; return S_OK; }
static HRESULT STDMETHODCALLTYPE ua_pattern(IRawElementProviderSimple* p, PATTERNID id, IUnknown** out) {
    UaObj* o = UA_OF(p, simple);
    *out = NULL;
    const A11yCtl* c = ua_ctl(o);
    if (c) {
        void* it = NULL;
        if (id == 10002 && (c->value[0] || c->role == AR_TEXTBOX)) it = &o->val;
        if (id == 10015 && c->role == AR_CHECKBOX) it = &o->tog;
        if (id == 10010 && (c->role == AR_RADIO || c->role == AR_TAB || c->role == AR_ITEM)) it = &o->sel;
        if (it) { InterlockedIncrement(&o->ref); *out = (IUnknown*)it; }
    }
    px_unlock();
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ua_property(IRawElementProviderSimple* p, PROPERTYID id, VARIANT* out) {
    static const int type[AR_COUNT] = { 50000, 50002, 50013, 50004, 50020, 50005, 50015, 50012, 50007, 50019, 50011, 50026, 50006 };
    UaObj* o = UA_OF(p, simple);
    memset(out, 0, sizeof(*out));                /* VT_EMPTY: UI Automation asks the window */
    if (o->idx < 0) return S_OK;
    const A11yCtl* c = ua_ctl(o);
    HRESULT r = c ? S_OK : UA_GONE;
    if (c) {
        if (id == 30003) ua_int_variant(out, type[c->role]);
        else if (id == 30005) ua_text_variant(out, c->name);
        else if (id == 30008) ua_bool_variant(out, (c->state & AS_FOCUSED) && GetForegroundWindow() == o->hwnd);
        else if (id == 30009) ua_bool_variant(out, c->role != AR_LABEL && c->role != AR_GROUP && c->role != AR_IMAGE);
        else if (id == 30010) ua_bool_variant(out, !(c->state & AS_DISABLED));
        else if (id == 30016 || id == 30017) ua_bool_variant(out, true);
    }
    px_unlock();
    return r;
}
static HRESULT STDMETHODCALLTYPE ua_host(IRawElementProviderSimple* p, IRawElementProviderSimple** out) {
    UaObj* o = UA_OF(p, simple);
    *out = NULL;
    return o->idx < 0 ? UA.HostFromHwnd(o->hwnd, out) : S_OK;
}

static HRESULT STDMETHODCALLTYPE ua_navigate(IRawElementProviderFragment* p, enum NavigateDirection dir, IRawElementProviderFragment** out) {
    UaObj* o = UA_OF(p, frag);
    *out = NULL;
    A11yWin* a = ua_list(o->hwnd);
    int n = a ? a->n : 0, to = -2;
    px_unlock();
    if (o->idx < 0) {
        if (dir == NavigateDirection_FirstChild && n) to = 0;
        if (dir == NavigateDirection_LastChild && n) to = n - 1;
    } else {
        if (dir == NavigateDirection_Parent) to = -1;
        if (dir == NavigateDirection_NextSibling && o->idx + 1 < n) to = o->idx + 1;
        if (dir == NavigateDirection_PreviousSibling && o->idx > 0) to = o->idx - 1;
    }
    if (to >= -1) { UaObj* t = ua_new(o->hwnd, to); if (t) *out = &t->frag; }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ua_runtime_id(IRawElementProviderFragment* p, SAFEARRAY** out) {
    UaObj* o = UA_OF(p, frag);
    *out = NULL;
    if (o->idx < 0) return S_OK;
    int part[2] = { 3 /* UiaAppendRuntimeId */, o->idx + 1 };
    *out = UA.Vector(VT_I4, 0, 2);
    if (!*out) return E_OUTOFMEMORY;
    for (LONG i = 0; i < 2; i++) UA.Put(*out, &i, &part[i]);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ua_bounds(IRawElementProviderFragment* p, struct UiaRect* out) {
    UaObj* o = UA_OF(p, frag);
    memset(out, 0, sizeof(*out));
    if (o->idx < 0) return S_OK;
    const A11yCtl* c = ua_ctl(o);
    A11yCtl k = { 0, 0, 0, 0, 0, 0, NULL, NULL };
    if (c) k = *c;
    px_unlock();
    if (!c) return UA_GONE;
    POINT at = { k.x, k.y };
    ClientToScreen(o->hwnd, &at);
    out->left = at.x; out->top = at.y; out->width = k.w; out->height = k.h;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ua_embedded(IRawElementProviderFragment* p, SAFEARRAY** out) { (void)p; *out = NULL; return S_OK; }
static HRESULT STDMETHODCALLTYPE ua_set_focus(IRawElementProviderFragment* p) { (void)p; return UA_NOT_NOW; }
static HRESULT STDMETHODCALLTYPE ua_fragment_root(IRawElementProviderFragment* p, IRawElementProviderFragmentRoot** out) {
    UaObj* t = ua_new(UA_OF(p, frag)->hwnd, -1);
    *out = t ? &t->root : NULL;
    return t ? S_OK : E_OUTOFMEMORY;
}

static HRESULT STDMETHODCALLTYPE ua_from_point(IRawElementProviderFragmentRoot* p, double x, double y, IRawElementProviderFragment** out) {
    UaObj* o = UA_OF(p, root);
    *out = NULL;
    POINT at = { (LONG)x, (LONG)y };
    ScreenToClient(o->hwnd, &at);
    A11yWin* a = ua_list(o->hwnd);
    int hit = -1;
    for (int i = 0; a && i < a->n; i++) {
        const A11yCtl* c = &a->v[i];
        if (at.x >= c->x && at.y >= c->y && at.x < c->x + c->w && at.y < c->y + c->h) hit = i;
    }
    px_unlock();
    UaObj* t = ua_new(o->hwnd, hit);
    if (t) *out = &t->frag;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ua_get_focus(IRawElementProviderFragmentRoot* p, IRawElementProviderFragment** out) {
    UaObj* o = UA_OF(p, root);
    *out = NULL;
    A11yWin* a = ua_list(o->hwnd);
    int at = a ? a11y_focus(a->v, a->n) : -1;
    px_unlock();
    if (at >= 0) { UaObj* t = ua_new(o->hwnd, at); if (t) *out = &t->frag; }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ua_set_value(IValueProvider* p, LPCWSTR v) { (void)p; (void)v; return UA_NOT_NOW; }
static HRESULT STDMETHODCALLTYPE ua_get_value(IValueProvider* p, BSTR* out) {
    const A11yCtl* c = ua_ctl(UA_OF(p, val));
    *out = NULL;
    if (c) { VARIANT v; ua_text_variant(&v, c->value); *out = v.bstrVal; }
    px_unlock();
    return c ? S_OK : UA_GONE;
}
static HRESULT STDMETHODCALLTYPE ua_read_only(IValueProvider* p, BOOL* out) { (void)p; *out = TRUE; return S_OK; }
static HRESULT STDMETHODCALLTYPE ua_toggle(IToggleProvider* p) { (void)p; return UA_NOT_NOW; }
static HRESULT STDMETHODCALLTYPE ua_toggle_state(IToggleProvider* p, enum ToggleState* out) {
    const A11yCtl* c = ua_ctl(UA_OF(p, tog));
    *out = c && (c->state & AS_CHECKED) ? ToggleState_On : ToggleState_Off;
    px_unlock();
    return c ? S_OK : UA_GONE;
}
static HRESULT STDMETHODCALLTYPE ua_select(ISelectionItemProvider* p) { (void)p; return UA_NOT_NOW; }
static HRESULT STDMETHODCALLTYPE ua_is_selected(ISelectionItemProvider* p, BOOL* out) {
    const A11yCtl* c = ua_ctl(UA_OF(p, sel));
    *out = c && (c->state & (c->role == AR_RADIO ? AS_CHECKED | AS_SELECTED : AS_SELECTED));
    px_unlock();
    return c ? S_OK : UA_GONE;
}
static HRESULT STDMETHODCALLTYPE ua_container(ISelectionItemProvider* p, IRawElementProviderSimple** out) { (void)p; *out = NULL; return S_OK; }

static IRawElementProviderSimpleVtbl ua_simple_v = { ua_simple_q, ua_simple_a, ua_simple_r, ua_options, ua_pattern, ua_property, ua_host };
static IRawElementProviderFragmentVtbl ua_frag_v = { ua_frag_q, ua_frag_a, ua_frag_r, ua_navigate, ua_runtime_id, ua_bounds, ua_embedded, ua_set_focus, ua_fragment_root };
static IRawElementProviderFragmentRootVtbl ua_root_v = { ua_root_q, ua_root_a, ua_root_r, ua_from_point, ua_get_focus };
static IValueProviderVtbl ua_val_v = { ua_val_q, ua_val_a, ua_val_r, ua_set_value, ua_get_value, ua_read_only };
static IToggleProviderVtbl ua_tog_v = { ua_tog_q, ua_tog_a, ua_tog_r, ua_toggle, ua_toggle_state };
static ISelectionItemProviderVtbl ua_sel_v = { ua_sel_q, ua_sel_a, ua_sel_r, ua_select, ua_select, ua_select, ua_is_selected, ua_container };

static UaObj* ua_new(HWND hwnd, int idx) {
    UaObj* o = (UaObj*)calloc(1, sizeof(*o));
    if (!o) return NULL;
    o->simple.lpVtbl = &ua_simple_v; o->frag.lpVtbl = &ua_frag_v; o->root.lpVtbl = &ua_root_v;
    o->val.lpVtbl = &ua_val_v; o->tog.lpVtbl = &ua_tog_v; o->sel.lpVtbl = &ua_sel_v;
    o->ref = 1; o->hwnd = hwnd; o->idx = idx;
    return o;
}

/* Called by the window procedures before they take the lock (UI Automation may call back on another thread meanwhile).
   A window the program never described answers as before. */
static bool a11y_win_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT* out) {
    if (msg != WM_GETOBJECT || (long)lp != -25 /* UiaRootObjectId */) return false;
    A11yWin* a = ua_list(hwnd);
    px_unlock();
    if (!a || !ua_load()) return false;
    UaObj* o = ua_new(hwnd, -1);
    if (!o) return false;
    *out = UA.ReturnProvider(hwnd, wp, lp, &o->simple);
    ua_release(o);
    return true;
}

typedef struct { int id; const A11yCtl* old; int on; } UaPub;
static void ua_raise_toggle(UaObj* o, int prop, bool was, bool is) {
    VARIANT a, b;
    ua_int_variant(&a, was); ua_int_variant(&b, is);
    UA.Changed(&o->simple, prop, a, b);
}
/* on the window thread, while the program thread waits in win_call: the lists do not change */
static LRESULT ua_do_publish(void* arg) {
    UaPub* u = (UaPub*)arg;
    HWND h = win_of(u->id == 0 ? 0 : px_wslot(u->id) + 1);
    A11yWin* a = a11y_find(u->id);
    if (!h || !a || !ua_load() || !UA.Listening()) return 0;
    bool reshaped = a11y_reshaped(u->old, u->on, a->v, a->n);
    if (reshaped) {
        UaObj* r = ua_new(h, -1);
        if (r) { UA.Reshaped(&r->simple, 2 /* ChildrenInvalidated */, NULL, 0); ua_release(r); }
    }
    for (int i = 0; !reshaped && i < a->n; i++) {
        const A11yCtl *p = &u->old[i], *c = &a->v[i];
        UaObj* o = ua_new(h, i);
        if (!o) break;
        VARIANT was, is;
        if (strcmp(p->name, c->name) != 0) { ua_text_variant(&was, p->name); ua_text_variant(&is, c->name); UA.Changed(&o->simple, 30005, was, is); }
        if (strcmp(p->value, c->value) != 0) { ua_text_variant(&was, p->value); ua_text_variant(&is, c->value); UA.Changed(&o->simple, 30045, was, is); }
        if (c->role == AR_CHECKBOX && ((p->state ^ c->state) & AS_CHECKED)) ua_raise_toggle(o, 30086, p->state & AS_CHECKED, c->state & AS_CHECKED);
        ua_release(o);
    }
    int was = a11y_focus(u->old, u->on), is = a11y_focus(a->v, a->n);
    if (is >= 0 && (reshaped || was != is || strcmp(u->old[was].name, a->v[is].name) != 0)) {
        UaObj* o = ua_new(h, is);
        if (o) { UA.Event(&o->simple, 20005 /* focus changed */); ua_release(o); }
    }
    return 0;
}
static void a11y_publish(int id, const A11yCtl* old, int on) {
    UaPub u = { id, old, on };
    if (g_px_helper) win_call(ua_do_publish, &u);
}

#elif defined(__APPLE__)
/* ---------------------------------------------------------------- macOS: NSAccessibility (UNTESTED-MAC)
   One NSAccessibilityElement for each control, made anew at every publish and set as the children of the content view. */
static void a11y_publish(int wid, const A11yCtl* old, int on) {
    static const char* const role[AR_COUNT] = { "AXButton", "AXCheckBox", "AXRadioButton", "AXTextField", "AXStaticText", "AXLink",
        "AXSlider", "AXProgressIndicator", "AXStaticText", "AXRadioButton", "AXMenuItem", "AXGroup", "AXImage" };
    A11yWin* a = a11y_find(wid);
    int idx = wid == 0 ? 0 : px_wslot(wid) + 1;
    if (!a || !g_mapp || idx < 0 || idx >= g_sw_n || !g_sw[idx].open || !g_sw[idx].nat) return;
    if (!mc_getClass("NSAccessibilityElement")) return;
    id pool = mo0(mo0(mc_cls("NSAutoreleasePool"), "alloc"), "init");
    id view = mo0((id)g_sw[idx].nat, "contentView");
    id list = mo0(mc_cls("NSMutableArray"), "array");
    id focused = NULL;
    for (int i = 0; i < a->n; i++) {
        const A11yCtl* c = &a->v[i];
        MRect r = { { (double)c->x, (double)(g_sw[idx].h - c->y - c->h) }, { (double)c->w, (double)c->h } };
        id el = ((id (*)(id, SEL, id, MRect, id, id))mc_msg)(mc_cls("NSAccessibilityElement"),
            MS("accessibilityElementWithRole:frame:label:parent:"), m_str(role[c->role]), r, m_str(c->name), view);
        if (!el) continue;
        ((void (*)(id, SEL, MRect))mc_msg)(el, MS("setAccessibilityFrameInParentSpace:"), r);
        if (c->role == AR_CHECKBOX || c->role == AR_RADIO || c->role == AR_TAB)
            mv1(el, "setAccessibilityValue:", ((id (*)(id, SEL, long))mc_msg)(mc_cls("NSNumber"), MS("numberWithInteger:"),
                (c->state & (c->role == AR_TAB ? AS_SELECTED : AS_CHECKED)) != 0));
        else if (c->role == AR_LABEL) mv1(el, "setAccessibilityValue:", m_str(c->name));
        else if (c->value[0] || c->role == AR_TEXTBOX) mv1(el, "setAccessibilityValue:", m_str(c->value));
        mv_b(el, "setAccessibilityEnabled:", !(c->state & AS_DISABLED));
        mv_b(el, "setAccessibilitySelected:", (c->state & AS_SELECTED) != 0);
        mv_b(el, "setAccessibilityFocused:", (c->state & AS_FOCUSED) != 0);
        if (c->state & AS_FOCUSED) focused = el;
        mv1(list, "addObject:", el);
    }
    mv_b(view, "setAccessibilityElement:", 1);
    mv1(view, "setAccessibilityRole:", m_str("AXGroup"));
    mv1(view, "setAccessibilityChildren:", list);
    void (*post)(id, id) = NULL;
    *(void**)(void*)&post = dlsym(dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", 2), "NSAccessibilityPostNotification");
    if (post) {
        if (a11y_reshaped(old, on, a->v, a->n)) post(view, m_str("AXLayoutChanged"));
        int was = a11y_focus(old, on), is = a11y_focus(a->v, a->n);
        if (focused) {
            mv1(g_mapp, "setAccessibilityApplicationFocusedUIElement:", focused);
            if (was != is || strcmp(old[was].name, a->v[is].name) != 0 || strcmp(old[was].value, a->v[is].value) != 0 || old[was].state != a->v[is].state)
                post(focused, m_str("AXFocusedUIElementChanged"));
        }
    }
    mv0(pool, "release");
}

#elif defined(__linux__) && ULONG_MAX > 0xffffffffUL && !defined(HUA_NO_X11)
/* ---------------------------------------------------------------- Linux: AT-SPI over D-Bus
   libdbus-1 is loaded at run time, at the first list a program publishes for a real window; without it or without an
   accessibility bus nothing happens. Objects: the application (.../root), a frame per window (.../w<id>) and a child per
   control (.../w<id>_<idx>). Requests are answered while the program waits in ui.step or the event loop. */
typedef struct { void* p[16]; } DIter;
typedef struct { const char* name; const char* message; void* pad[6]; } DErr;
#define A11Y_DBUS(F) \
    F(void, error_init, (DErr*)) F(void, error_free, (DErr*)) F(void*, bus_get_private, (int, DErr*)) \
    F(void*, connection_open_private, (const char*, DErr*)) F(uint32_t, bus_register, (void*, DErr*)) \
    F(const char*, bus_get_unique_name, (void*)) F(void, connection_set_exit_on_disconnect, (void*, uint32_t)) \
    F(void, connection_close, (void*)) F(void, connection_unref, (void*)) F(uint32_t, connection_get_unix_fd, (void*, int*)) \
    F(uint32_t, connection_send, (void*, void*, uint32_t*)) F(void, connection_flush, (void*)) \
    F(void*, connection_send_with_reply_and_block, (void*, void*, int, DErr*)) F(uint32_t, connection_read_write, (void*, int)) \
    F(void*, connection_pop_message, (void*)) \
    F(void*, message_new_method_call, (const char*, const char*, const char*, const char*)) \
    F(void*, message_new_method_return, (void*)) F(void*, message_new_error, (void*, const char*, const char*)) \
    F(void*, message_new_signal, (const char*, const char*, const char*)) F(void, message_unref, (void*)) \
    F(int, message_get_type, (void*)) F(const char*, message_get_path, (void*)) F(const char*, message_get_interface, (void*)) \
    F(const char*, message_get_member, (void*)) F(uint32_t, message_iter_init, (void*, DIter*)) \
    F(void, message_iter_init_append, (void*, DIter*)) F(uint32_t, message_iter_append_basic, (DIter*, int, const void*)) \
    F(uint32_t, message_iter_open_container, (DIter*, int, const char*, DIter*)) F(uint32_t, message_iter_close_container, (DIter*, DIter*)) \
    F(int, message_iter_get_arg_type, (DIter*)) F(void, message_iter_get_basic, (DIter*, void*)) F(uint32_t, message_iter_next, (DIter*)) \
    F(void, message_iter_recurse, (DIter*, DIter*))
#define A11Y_FIELD(ret, name, args) ret (*name) args;
static struct { A11Y_DBUS(A11Y_FIELD) } DB;

#define AT_PATH "/org/a11y/atspi/accessible/"
#define AT_NULL "/org/a11y/atspi/null"
static void* g_at = NULL;               /* the connection to the accessibility bus */
static bool g_at_tried = false;
static char g_at_name[64], g_at_desk_name[64], g_at_desk_path[128], g_at_title[128];
static int g_at_focus_win = -1;         /* id of the window with the keyboard, -1 none */

static bool at_load(void) {
    if (!dlopen) return false;
    void* h = dlopen("libdbus-1.so.3", 2);
    if (!h) return false;
    bool ok = true;
#define A11Y_SYM(ret, name, args) *(void**)(void*)&DB.name = dlsym(h, "dbus_" #name); ok = ok && DB.name;
    A11Y_DBUS(A11Y_SYM)
    return ok;
}

static void at_str(DIter* i, const char* s) { DB.message_iter_append_basic(i, 's', &s); }
static void at_int(DIter* i, int32_t v) { DB.message_iter_append_basic(i, 'i', &v); }
static void at_uint(DIter* i, uint32_t v) { DB.message_iter_append_basic(i, 'u', &v); }
static void at_bool(DIter* i, uint32_t v) { DB.message_iter_append_basic(i, 'b', &v); }
static void at_double(DIter* i, double v) { DB.message_iter_append_basic(i, 'd', &v); }
/* an object reference (so); path "" is nothing */
static void at_ref(DIter* i, const char* name, const char* path) {
    DIter s;
    const char* n = *path ? name : "";
    const char* p = *path ? path : AT_NULL;
    DB.message_iter_open_container(i, 'r', NULL, &s);
    at_str(&s, n);
    DB.message_iter_append_basic(&s, 'o', &p);
    DB.message_iter_close_container(i, &s);
}
static void at_path(char* out, size_t cap, int win, int idx) {
    if (win < 0) snprintf(out, cap, AT_PATH "root");
    else if (idx < 0) snprintf(out, cap, AT_PATH "w%d", win);
    else snprintf(out, cap, AT_PATH "w%d_%d", win, idx);
}
static void at_child_ref(DIter* i, int win, int idx) { char p[96]; at_path(p, sizeof(p), win, idx); at_ref(i, g_at_name, p); }

/* the windows that are open, in slot order */
static int at_window(int nth) {
    for (int i = 0; i < g_sw_n; i++) if (g_sw[i].open && nth-- == 0) return i;
    return -1;
}
static int at_slot(int win) {
    for (int i = 0; i < g_sw_n; i++) if (g_sw[i].open && sw_id(i) == win) return i;
    return -1;
}

typedef struct { int win, idx, slot, count; const A11yCtl* c; } AtNode;   /* win -1: the application */
static bool at_node(const char* path, AtNode* n) {
    n->win = n->idx = n->slot = -1; n->count = 0; n->c = NULL;
    if (!path || strncmp(path, AT_PATH, strlen(AT_PATH)) != 0) return false;
    path += strlen(AT_PATH);
    if (strcmp(path, "root") == 0) { while (at_window(n->count) >= 0) n->count++; return true; }
    if (sscanf(path, "w%d_%d", &n->win, &n->idx) < 1 || n->win < 0) return false;
    n->slot = at_slot(n->win);
    if (n->slot < 0) return false;
    A11yWin* a = a11y_find(n->win);
    if (strchr(path, '_')) {
        if (!a || n->idx < 0 || n->idx >= a->n) return false;
        n->c = &a->v[n->idx];
    } else {
        n->idx = -1;
        n->count = a ? a->n : 0;
    }
    return true;
}
static uint32_t at_role(const AtNode* n) {
    static const uint32_t role[AR_COUNT] = { 43, 7, 44, 79, 29, 88, 51, 42, 32, 37, 35, 39, 27 };
    return n->c ? role[n->c->role] : n->win < 0 ? 75 : 23;
}
static const char* at_role_name(const AtNode* n) {
    static const char* const name[AR_COUNT] = { "push button", "check box", "radio button", "entry", "label", "link", "slider",
                                                "progress bar", "list item", "page tab", "menu item", "panel", "image" };
    return n->c ? name[n->c->role] : n->win < 0 ? "application" : "frame";
}
static const char* at_name(const AtNode* n) { return n->c ? n->c->name : g_at_title; }
static void at_states(const AtNode* n, uint32_t s[2]) {
    s[0] = 1u << 8 | 1u << 24 | 1u << 25 | 1u << 30;               /* enabled, sensitive, showing, visible */
    s[1] = 0;
    if (!n->c) { if (n->win >= 0 && n->win == g_at_focus_win) s[0] |= 1u << 1; return; }
    const A11yCtl* c = n->c;
    if (c->state & AS_DISABLED) s[0] &= ~(1u << 8 | 1u << 24);
    if (c->role != AR_LABEL && c->role != AR_GROUP && c->role != AR_IMAGE) s[0] |= 1u << 11;
    if (c->state & AS_FOCUSED) s[0] |= 1u << 12;
    if (c->state & AS_CHECKED) s[0] |= 1u << 4;
    if (c->state & AS_SELECTED) s[0] |= 1u << 23;
    if (c->role == AR_CHECKBOX || c->role == AR_RADIO) s[1] |= 1u << (41 - 32);
    if (c->role == AR_TAB || c->role == AR_ITEM) s[0] |= 1u << 22;
    if (c->role == AR_TEXTBOX) s[1] |= 1u << (43 - 32);               /* read only: a screen reader cannot type into it */
}
static void at_parent(DIter* i, const AtNode* n) {
    if (n->win < 0) at_ref(i, g_at_desk_name, g_at_desk_path);
    else at_child_ref(i, n->idx < 0 ? -1 : n->win, -1);
}
static void at_child(DIter* i, const AtNode* n, int at) {
    if (at < 0 || at >= n->count) at_ref(i, "", "");
    else if (n->win < 0) at_child_ref(i, sw_id(at_window(at)), -1);
    else at_child_ref(i, n->win, at);
}
static int at_chars(const char* s) { int n = 0; for (; *s; s++) n += (*s & 0xC0) != 0x80; return n; }
static const char* at_skip(const char* s, int chars) {
    while (*s && chars > 0) { s++; while ((*s & 0xC0) == 0x80) s++; chars--; }
    return s;
}
static const char* at_text(const AtNode* n) { return !n->c ? "" : n->c->role == AR_LABEL ? n->c->name : n->c->value; }

/* where the node is: on the screen (coord 0) or in its window */
static void at_extents(const AtNode* n, uint32_t coord, int32_t r[4]) {
    r[0] = r[1] = r[2] = r[3] = 0;
    if (n->win < 0) return;
    if (n->c) { r[0] = n->c->x; r[1] = n->c->y; r[2] = n->c->w; r[3] = n->c->h; }
    else { r[2] = g_sw[n->slot].w; r[3] = g_sw[n->slot].h; }
    if (coord == 0) {
        int rx = 0, ry = 0;
        unsigned long child;
        X.TranslateCoordinates(g_xdpy, g_sw[n->slot].xwin, g_x_root, 0, 0, &rx, &ry, &child);
        r[0] += rx; r[1] += ry;
    }
}

/* one property as a variant; false when there is no such property */
static bool at_property(DIter* out, const AtNode* n, const char* name) {
    static const char* const text[] = { "Name", "Description", "Locale", "AccessibleId", "ToolkitName", "Version", "AtspiVersion" };
    DIter v;
    const char* s = NULL;
    for (int i = 0; i < 7; i++) if (strcmp(name, text[i]) == 0) s = i == 0 ? at_name(n) : i == 4 ? "Hooah" : i == 5 ? "1" : i == 6 ? "2.1" : "";
    bool num = strcmp(name, "ChildCount") == 0 || strcmp(name, "CharacterCount") == 0 || strcmp(name, "CaretOffset") == 0 || strcmp(name, "Id") == 0;
    bool val = strstr(name, "Value") || strcmp(name, "MinimumIncrement") == 0;
    const char* sig = s ? "s" : num ? "i" : strcmp(name, "Parent") == 0 ? "(so)" : val ? "d" : NULL;
    if (!sig) return false;
    DB.message_iter_open_container(out, 'v', sig, &v);
    if (s) at_str(&v, s);
    else if (num) at_int(&v, strcmp(name, "ChildCount") == 0 ? n->count : strcmp(name, "CharacterCount") == 0 ? at_chars(at_text(n)) : 0);
    else if (val) at_double(&v, strcmp(name, "CurrentValue") == 0 ? strtod(at_text(n), NULL) : strcmp(name, "MaximumValue") == 0 ? 100 : 0);
    else at_parent(&v, n);
    DB.message_iter_close_container(out, &v);
    return true;
}

/* the reply to one call, NULL for "unknown" */
static void* at_answer(void* m) {
    const char* iface = DB.message_get_interface(m);
    const char* f = DB.message_get_member(m);
    const char* path = DB.message_get_path(m);
    AtNode n;
    if (f && path && strcmp(path, "/org/a11y/atspi/cache") == 0 && strcmp(f, "GetItems") == 0) {   /* nothing is cached: ask each object */
        void* r = DB.message_new_method_return(m);
        DIter out, a;
        if (!r) return NULL;
        DB.message_iter_init_append(r, &out);
        DB.message_iter_open_container(&out, 'a', "((so)(so)(so)iiassusau)", &a);
        DB.message_iter_close_container(&out, &a);
        return r;
    }
    if (!f || !at_node(path, &n)) return NULL;
    DIter in, out, a, e;
    const char* s1 = "", *s2 = "";
    int32_t i1 = 0, i2 = 0, i3 = 0;
    uint32_t u = 0;
    int ints = 0;
    for (uint32_t more = DB.message_iter_init(m, &in); more; more = DB.message_iter_next(&in)) {
        int t = DB.message_iter_get_arg_type(&in);
        if (t == 's') { const char** to = *s1 ? &s2 : &s1; DB.message_iter_get_basic(&in, to); }
        if (t == 'i') { int32_t* to = ints == 0 ? &i1 : ints == 1 ? &i2 : &i3; if (ints < 3) DB.message_iter_get_basic(&in, to); ints++; }
        if (t == 'u') DB.message_iter_get_basic(&in, &u);
    }
    void* r = DB.message_new_method_return(m);
    if (!r) return NULL;
    DB.message_iter_init_append(r, &out);
    if (iface && strcmp(iface, "org.freedesktop.DBus.Properties") == 0) {
        static const char* const all[] = { "Name", "Description", "Parent", "ChildCount", "Locale", "AccessibleId" };
        if (strcmp(f, "Get") == 0 && at_property(&out, &n, s2)) return r;
        if (strcmp(f, "Set") == 0) return r;                       /* the registry numbers the application */
        if (strcmp(f, "GetAll") == 0) {
            DB.message_iter_open_container(&out, 'a', "{sv}", &a);
            for (int i = 0; strstr(s1, "Accessible") && i < 6; i++) {
                DB.message_iter_open_container(&a, 'e', NULL, &e);
                at_str(&e, all[i]);
                at_property(&e, &n, all[i]);
                DB.message_iter_close_container(&a, &e);
            }
            DB.message_iter_close_container(&out, &a);
            return r;
        }
    }
    else if (strcmp(f, "GetRole") == 0) { at_uint(&out, at_role(&n)); return r; }
    else if (strcmp(f, "GetRoleName") == 0 || strcmp(f, "GetLocalizedRoleName") == 0) { at_str(&out, at_role_name(&n)); return r; }
    else if (strcmp(f, "GetState") == 0) {
        uint32_t st[2];
        at_states(&n, st);
        DB.message_iter_open_container(&out, 'a', "u", &a);
        at_uint(&a, st[0]); at_uint(&a, st[1]);
        DB.message_iter_close_container(&out, &a);
        return r;
    }
    else if (strcmp(f, "GetChildAtIndex") == 0) { at_child(&out, &n, i1); return r; }
    else if (strcmp(f, "GetChildren") == 0) {
        DB.message_iter_open_container(&out, 'a', "(so)", &a);
        for (int i = 0; i < n.count; i++) at_child(&a, &n, i);
        DB.message_iter_close_container(&out, &a);
        return r;
    }
    else if (strcmp(f, "GetIndexInParent") == 0) {
        int at = n.idx;
        if (n.win >= 0 && !n.c) { at = 0; while (at_window(at) >= 0 && at_window(at) != n.slot) at++; }
        at_int(&out, n.win < 0 ? 0 : at);
        return r;
    }
    else if (strcmp(f, "GetApplication") == 0) { at_child_ref(&out, -1, -1); return r; }
    else if (strcmp(f, "GetRelationSet") == 0) {
        DB.message_iter_open_container(&out, 'a', "(ua(so))", &a);
        DB.message_iter_close_container(&out, &a);
        return r;
    }
    else if (strcmp(f, "GetAttributes") == 0) {
        DB.message_iter_open_container(&out, 'a', "{ss}", &a);
        if (n.c && n.c->value[0]) {
            DB.message_iter_open_container(&a, 'e', NULL, &e);
            at_str(&e, "valuetext"); at_str(&e, n.c->value);
            DB.message_iter_close_container(&a, &e);
        }
        DB.message_iter_close_container(&out, &a);
        return r;
    }
    else if (strcmp(f, "GetInterfaces") == 0) {
        DB.message_iter_open_container(&out, 'a', "s", &a);
        at_str(&a, "org.a11y.atspi.Accessible");
        if (n.win < 0) at_str(&a, "org.a11y.atspi.Application");
        else at_str(&a, "org.a11y.atspi.Component");
        if (*at_text(&n) || (n.c && n.c->role == AR_TEXTBOX)) at_str(&a, "org.a11y.atspi.Text");
        if (n.c && (n.c->role == AR_SLIDER || n.c->role == AR_PROGRESS)) at_str(&a, "org.a11y.atspi.Value");
        DB.message_iter_close_container(&out, &a);
        return r;
    }
    else if (strcmp(f, "GetText") == 0) {
        const char* from = at_skip(at_text(&n), i1);
        const char* to = i2 < 0 ? from + strlen(from) : at_skip(from, i2 - (i1 > 0 ? i1 : 0));
        char* cut = (char*)xmalloc((size_t)(to - from) + 1);
        memcpy(cut, from, (size_t)(to - from));
        cut[to - from] = 0;
        at_str(&out, cut);
        xfree(cut);
        return r;
    }
    else if (strcmp(f, "GetExtents") == 0) {
        int32_t at[4];
        at_extents(&n, u, at);
        DB.message_iter_open_container(&out, 'r', NULL, &a);
        for (int i = 0; i < 4; i++) at_int(&a, at[i]);
        DB.message_iter_close_container(&out, &a);
        return r;
    }
    else if (strcmp(f, "Contains") == 0 || strcmp(f, "GetAccessibleAtPoint") == 0) {
        int32_t at[4];
        at_extents(&n, u, at);
        bool inside = i1 >= at[0] && i2 >= at[1] && i1 < at[0] + at[2] && i2 < at[1] + at[3];
        if (f[0] == 'C') { at_bool(&out, inside); return r; }
        int hit = -1;
        for (int i = 0; n.win >= 0 && !n.c && i < n.count; i++) {
            const A11yCtl* c = &a11y_find(n.win)->v[i];
            int x = i1 - (u == 0 ? at[0] : 0), y = i2 - (u == 0 ? at[1] : 0);
            if (x >= c->x && y >= c->y && x < c->x + c->w && y < c->y + c->h) hit = i;
        }
        if (hit >= 0) at_child(&out, &n, hit); else at_ref(&out, "", "");
        return r;
    }
    DB.message_unref(r);
    return NULL;
}

static void a11y_lx_pump(void) {
    if (!g_at) return;
    DB.connection_read_write(g_at, 0);
    void* m;
    while ((m = DB.connection_pop_message(g_at))) {
        if (DB.message_get_type(m) == 1) {                          /* a method call */
            void* r = at_answer(m);
            if (!r) r = DB.message_new_error(m, "org.freedesktop.DBus.Error.UnknownMethod", "not offered");
            if (r) { DB.connection_send(g_at, r, NULL); DB.message_unref(r); }
        }
        DB.message_unref(m);
        DB.connection_read_write(g_at, 0);
    }
}
static int a11y_lx_fd(void) {
    int fd = -1;
    if (g_at && !DB.connection_get_unix_fd(g_at, &fd)) fd = -1;
    return fd;
}

/* an event: (detail, n1, n2, value); the value is a child reference when child is 0 or more, else a string */
static void at_signal(int win, int idx, const char* group, const char* name, const char* detail, int n1, const char* text, int child) {
    char path[96], iface[48];
    at_path(path, sizeof(path), win, idx);
    snprintf(iface, sizeof(iface), "org.a11y.atspi.Event.%s", group);
    void* m = DB.message_new_signal(path, iface, name);
    if (!m) return;
    DIter out, v, a;
    DB.message_iter_init_append(m, &out);
    at_str(&out, detail);
    at_int(&out, n1);
    at_int(&out, 0);
    DB.message_iter_open_container(&out, 'v', child >= 0 ? "(so)" : "s", &v);
    if (child >= 0) at_child_ref(&v, win, child); else at_str(&v, text);
    DB.message_iter_close_container(&out, &v);
    DB.message_iter_open_container(&out, 'a', "{sv}", &a);
    DB.message_iter_close_container(&out, &a);
    DB.connection_send(g_at, m, NULL);
    DB.message_unref(m);
}

static void at_start(void) {
    if (g_at || g_at_tried) return;
    g_at_tried = true;
    if (!at_load()) return;
    DErr err;
    DB.error_init(&err);
    void* session = DB.bus_get_private(0, &err);
    if (!session) { DB.error_free(&err); return; }
    DB.connection_set_exit_on_disconnect(session, 0);
    void* ask = DB.message_new_method_call("org.a11y.Bus", "/org/a11y/bus", "org.a11y.Bus", "GetAddress");
    void* got = ask ? DB.connection_send_with_reply_and_block(session, ask, 2000, &err) : NULL;
    DIter it;
    const char* addr = NULL;
    if (got && DB.message_iter_init(got, &it) && DB.message_iter_get_arg_type(&it) == 's') DB.message_iter_get_basic(&it, &addr);
    void* bus = addr && *addr ? DB.connection_open_private(addr, &err) : NULL;
    if (ask) DB.message_unref(ask);
    if (got) DB.message_unref(got);
    DB.connection_close(session);
    DB.connection_unref(session);
    if (bus) DB.connection_set_exit_on_disconnect(bus, 0);
    if (!bus || !DB.bus_register(bus, &err)) { DB.error_free(&err); return; }
    snprintf(g_at_name, sizeof(g_at_name), "%s", DB.bus_get_unique_name(bus));
    g_at = bus;
    /* tell the registry that this application is here; it answers with the desktop it hangs on */
    void* embed = DB.message_new_method_call("org.a11y.atspi.Registry", AT_PATH "root", "org.a11y.atspi.Socket", "Embed");
    DIter out;
    DB.message_iter_init_append(embed, &out);
    at_child_ref(&out, -1, -1);
    void* back = DB.connection_send_with_reply_and_block(bus, embed, 2000, &err);
    if (back && DB.message_iter_init(back, &it) && DB.message_iter_get_arg_type(&it) == 'r') {
        DIter s;
        const char* name = "", *path = "";
        DB.message_iter_recurse(&it, &s);
        DB.message_iter_get_basic(&s, &name);
        if (DB.message_iter_next(&s)) DB.message_iter_get_basic(&s, &path);
        snprintf(g_at_desk_name, sizeof(g_at_desk_name), "%s", name);
        snprintf(g_at_desk_path, sizeof(g_at_desk_path), "%s", path);
    }
    DB.message_unref(embed);
    if (back) DB.message_unref(back); else DB.error_free(&err);
}

static void a11y_lx_title(const char* title) { if (!g_at_title[0]) snprintf(g_at_title, sizeof(g_at_title), "%s", title); }
static void a11y_lx_focus(int idx, bool in) {
    int win = sw_id(idx);
    if (in) g_at_focus_win = win; else if (g_at_focus_win == win) g_at_focus_win = -1;
    if (!g_at) return;
    at_signal(win, -1, "Window", in ? "Activate" : "Deactivate", "", 0, g_at_title, -1);
    DB.connection_flush(g_at);
}

static void a11y_publish(int id, const A11yCtl* old, int on) {
    A11yWin* a = a11y_find(id);
    if (!a || at_slot(id) < 0) return;
    at_start();
    if (!g_at) return;
    bool reshaped = a11y_reshaped(old, on, a->v, a->n);
    if (reshaped) {
        for (int i = on - 1; i >= 0; i--) at_signal(id, -1, "Object", "ChildrenChanged", "remove", i, "", i);
        for (int i = 0; i < a->n; i++) at_signal(id, -1, "Object", "ChildrenChanged", "add", i, "", i);
    }
    for (int i = 0; !reshaped && i < a->n; i++) {
        const A11yCtl *p = &old[i], *c = &a->v[i];
        if (strcmp(p->name, c->name) != 0) at_signal(id, i, "Object", "PropertyChange", "accessible-name", 0, c->name, -1);
        if (strcmp(p->value, c->value) != 0) at_signal(id, i, "Object", "PropertyChange", "accessible-value", 0, c->value, -1);
        if ((p->state ^ c->state) & AS_CHECKED) at_signal(id, i, "Object", "StateChanged", "checked", (c->state & AS_CHECKED) != 0, "", -1);
    }
    int was = a11y_focus(old, on), is = a11y_focus(a->v, a->n);
    if (reshaped || was != is || (is >= 0 && strcmp(old[was].name, a->v[is].name) != 0)) {
        if (!reshaped && was >= 0) at_signal(id, was, "Object", "StateChanged", "focused", 0, "", -1);
        if (is >= 0) at_signal(id, is, "Object", "StateChanged", "focused", 1, "", -1);
    }
    DB.connection_flush(g_at);
    a11y_lx_pump();
}
#else
static void a11y_publish(int id, const A11yCtl* old, int on) { (void)id; (void)old; (void)on; }
#endif

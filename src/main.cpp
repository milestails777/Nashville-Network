// NTBrowser: a small Win32/GDI browser for Windows NT 4.0 built on litehtml.
#include <windows.h>
#include <windowsx.h>
#include <process.h>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <litehtml.h>
#include <litehtml/url.h>
#include <litehtml/encodings.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS 4096
#include "stb_image.h"
#include "net.h"
#include <memory>
#include "js.h"

using namespace litehtml;

static std::wstring widen(const char* s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 1) return std::wstring();
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    w.resize(n - 1);
    return w;
}
static std::string narrow(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, 0);
    if (n) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}
static COLORREF rgb(const web_color& c) {  // blend translucency over white
    int a = c.alpha;
    return RGB((c.red * a + 255 * (255 - a)) / 255, (c.green * a + 255 * (255 - a)) / 255,
               (c.blue * a + 255 * (255 - a)) / 255);
}
static int R(float v) { return (int)(v >= 0 ? v + 0.5f : v - 0.5f); }
static RECT rect(const position& p) { RECT r = { R(p.x), R(p.y), R(p.x + p.width), R(p.y + p.height) }; return r; }
static void fill(HDC dc, const RECT& r, COLORREF c) {
    SetBkColor(dc, c);
    ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &r, L"", 0, NULL);
}

struct Image { HBITMAP color = NULL; int w = 0, h = 0; };

class Page : public document_container {
public:
    HDC dc;                       // measuring DC, created on the UI thread
    HDC paint_dc = NULL;          // set while painting (set_clip has no HDC argument)
    std::string url, base, title, security, error, anchor, clicked, pending_cursor;
    std::map<std::string, Image> images;
    int view_w = 800, view_h = 600;
    size_t image_bytes = 0;
    document::ptr doc;
    std::unique_ptr<Script> script;
    element::ptr script_target;
    bool loaded = false;           // after loading, the UI thread must not touch the network

    Page() { dc = CreateCompatibleDC(NULL); }
    ~Page() {
        script_target.reset();
        script.reset();
        doc.reset();
        for (auto& i : images) if (i.second.color) DeleteObject(i.second.color);
        DeleteDC(dc);
    }
    std::string absolute(const char* src, const char* baseurl) const {
        std::string b = baseurl && *baseurl ? baseurl : base;
        return resolve(litehtml::url(b), litehtml::url(src ? src : "")).str();
    }
    // never fetch plain-http resources from an https page
    std::string resource(const char* src, const char* baseurl) const {
        std::string u = absolute(src, baseurl);
        if (url.compare(0, 8, "https://") == 0 && u.compare(0, 7, "http://") == 0) u.insert(4, "s");
        return u;
    }

    uint_ptr create_font(const font_description& d, const document*, font_metrics* fm) override {
        std::string face = d.family.substr(0, d.family.find(','));
        face.erase(std::remove(face.begin(), face.end(), '"'), face.end());
        face.erase(std::remove(face.begin(), face.end(), '\''), face.end());
        std::string all = d.family;
        for (auto& c : all) c = (char)tolower((unsigned char)c);
        if (all.find("monospace") != std::string::npos) face = "Courier New";
        else if (all.find("sans-serif") != std::string::npos) face = "Arial";
        else if (all.find("serif") != std::string::npos) face = "Times New Roman";
        LOGFONTW lf = {};
        lf.lfHeight = -std::max(1, R(d.size));
        lf.lfWeight = d.weight;
        lf.lfItalic = d.style == font_style_italic;
        lf.lfUnderline = (d.decoration_line & text_decoration_line_underline) != 0;
        lf.lfStrikeOut = (d.decoration_line & text_decoration_line_line_through) != 0;
        lf.lfCharSet = DEFAULT_CHARSET;
        std::wstring w = widen(face.c_str());
        lstrcpynW(lf.lfFaceName, w.c_str(), LF_FACESIZE);
        HFONT f = CreateFontIndirectW(&lf);
        if (fm) {
            HGDIOBJ old = SelectObject(dc, f);
            TEXTMETRICW tm; GetTextMetricsW(dc, &tm);
            SIZE z; GetTextExtentPoint32W(dc, L"0", 1, &z);
            fm->font_size = d.size;
            fm->height = (float)(tm.tmHeight + tm.tmExternalLeading);
            fm->ascent = (float)tm.tmAscent;
            fm->descent = (float)tm.tmDescent;
            fm->x_height = tm.tmAscent * 0.6f;
            fm->ch_width = (float)z.cx;
            fm->sub_shift = d.size / 5;
            fm->super_shift = d.size / 3;
            SelectObject(dc, old);
        }
        return (uint_ptr)f;
    }
    void delete_font(uint_ptr f) override { DeleteObject((HFONT)f); }
    pixel_t text_width(const char* text, uint_ptr f) override {
        std::wstring w = widen(text);
        HGDIOBJ old = SelectObject(dc, (HFONT)f);
        SIZE s = {}; GetTextExtentPoint32W(dc, w.c_str(), (int)w.size(), &s);
        SelectObject(dc, old);
        return (float)s.cx;
    }
    void draw_text(uint_ptr hdc, const char* text, uint_ptr f, web_color color, const position& pos) override {
        if (!color.alpha) return;
        HDC h = (HDC)hdc;
        std::wstring w = widen(text);
        HGDIOBJ old = SelectObject(h, (HFONT)f);
        SetBkMode(h, TRANSPARENT);
        SetTextColor(h, rgb(color));
        TextOutW(h, R(pos.x), R(pos.y), w.c_str(), (int)w.size());
        SelectObject(h, old);
    }
    pixel_t pt_to_px(float pt) const override { return pt * GetDeviceCaps(dc, LOGPIXELSY) / 72.0f; }
    pixel_t get_default_font_size() const override { return 16; }
    const char* get_default_font_name() const override { return "Times New Roman"; }
    void draw_list_marker(uint_ptr hdc, const list_marker& m) override {
        HDC h = (HDC)hdc;
        if (m.marker_type != list_style_type_disc && m.marker_type != list_style_type_circle &&
            m.marker_type != list_style_type_square && m.marker_type != list_style_type_none) {
            std::string s = std::to_string(m.index) + ".";    // numbered and lettered lists use digits
            position p = m.pos; p.x = m.pos.x + m.pos.width - text_width(s.c_str(), m.font);
            draw_text(hdc, s.c_str(), m.font, m.color, p);
            return;
        }
        if (m.marker_type == list_style_type_none) return;
        RECT r = rect(m.pos);
        HBRUSH b = CreateSolidBrush(rgb(m.color));
        HPEN pen = CreatePen(PS_SOLID, 1, rgb(m.color));
        HGDIOBJ ob = SelectObject(h, m.marker_type == list_style_type_circle ? GetStockObject(NULL_BRUSH) : (HGDIOBJ)b);
        HGDIOBJ op = SelectObject(h, pen);
        if (m.marker_type == list_style_type_square) Rectangle(h, r.left, r.top, r.right, r.bottom);
        else Ellipse(h, r.left, r.top, r.right, r.bottom);
        SelectObject(h, ob); SelectObject(h, op);
        DeleteObject(b); DeleteObject(pen);
    }
    void load_image(const char* src, const char* baseurl, bool) override {
        std::string u = resource(src, baseurl);
        if (loaded || images.count(u)) return;
        Image& img = images[u];
        if (images.size() > 64 || image_bytes > 24u * 1024 * 1024) return;
        Response r = http_get(u);
        if (!r.error.empty() || r.status != 200) return;
        int w, h, n;
        if (!stbi_info_from_memory((const stbi_uc*)r.body.data(), (int)r.body.size(), &w, &h, &n) ||
            w <= 0 || h <= 0 || (double)w * h > 4e6) return;
        unsigned char* px = stbi_load_from_memory((const stbi_uc*)r.body.data(), (int)r.body.size(), &w, &h, &n, 4);
        if (!px) return;
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        void* bits = NULL;
        img.color = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (img.color) {
            unsigned char* d = (unsigned char*)bits;
            for (int i = 0; i < w * h; i++, d += 4) {     // flatten alpha onto white, RGBA -> BGRA
                unsigned char* s = px + i * 4; int a = s[3];
                d[0] = (s[2] * a + 255 * (255 - a)) / 255;
                d[1] = (s[1] * a + 255 * (255 - a)) / 255;
                d[2] = (s[0] * a + 255 * (255 - a)) / 255;
                d[3] = 0;
            }
            img.w = w; img.h = h; image_bytes += (size_t)w * h * 4;
        }
        stbi_image_free(px);
    }
    void get_image_size(const char* src, const char* baseurl, size& sz) override {
        auto i = images.find(resource(src, baseurl));
        if (i != images.end()) { sz.width = (float)i->second.w; sz.height = (float)i->second.h; }
    }
    void draw_image(uint_ptr hdc, const background_layer& l, const std::string& src, const std::string& baseurl) override {
        auto i = images.find(resource(src.c_str(), baseurl.c_str()));
        if (i == images.end() || !i->second.color) return;
        Image& img = i->second;
        HDC h = (HDC)hdc, mem = CreateCompatibleDC(h);
        HGDIOBJ old = SelectObject(mem, img.color);
        int save = SaveDC(h);
        RECT c = rect(l.clip_box);
        IntersectClipRect(h, c.left, c.top, c.right, c.bottom);
        int w = R(l.origin_box.width), ht = R(l.origin_box.height);
        if (w > 0 && ht > 0) {
            int x0 = R(l.origin_box.x), y0 = R(l.origin_box.y), x1 = x0, y1 = y0;
            bool rx = l.repeat == background_repeat_repeat || l.repeat == background_repeat_repeat_x;
            bool ry = l.repeat == background_repeat_repeat || l.repeat == background_repeat_repeat_y;
            RECT vis; GetClipBox(h, &vis);
            if (rx) { if (x0 > vis.left) x0 -= ((x0 - vis.left + w - 1) / w) * w; else x0 += ((vis.left - x0) / w) * w; x1 = vis.right; }
            if (ry) { if (y0 > vis.top) y0 -= ((y0 - vis.top + ht - 1) / ht) * ht; else y0 += ((vis.top - y0) / ht) * ht; y1 = vis.bottom; }
            SetStretchBltMode(h, COLORONCOLOR);
            int budget = 4096;
            for (int y = y0; y <= y1 && budget; y += ht) {
                for (int x = x0; x <= x1 && budget; x += w, budget--) {
                    StretchBlt(h, x, y, w, ht, mem, 0, 0, img.w, img.h, SRCCOPY);
                    if (!rx) break;
                }
                if (!ry) break;
            }
        }
        RestoreDC(h, save);
        SelectObject(mem, old);
        DeleteDC(mem);
    }
    void solid(uint_ptr h, const background_layer& l, const web_color& color) {
        if (color.alpha < 16) return;
        RECT r = rect(l.border_box), c = rect(l.clip_box), out;
        if (IntersectRect(&out, &r, &c)) fill((HDC)h, out, rgb(color));
    }
    void draw_solid_fill(uint_ptr h, const background_layer& l, const web_color& color) override { solid(h, l, color); }
    // gradients are approximated by their first colour in this version
    void draw_linear_gradient(uint_ptr h, const background_layer& l, const background_layer::linear_gradient& g) override { if (!g.color_points.empty()) solid(h, l, g.color_points[0].color); }
    void draw_radial_gradient(uint_ptr h, const background_layer& l, const background_layer::radial_gradient& g) override { if (!g.color_points.empty()) solid(h, l, g.color_points[0].color); }
    void draw_conic_gradient(uint_ptr h, const background_layer& l, const background_layer::conic_gradient& g) override { if (!g.color_points.empty()) solid(h, l, g.color_points[0].color); }
    void draw_borders(uint_ptr hdc, const borders& b, const position& p, bool) override {
        HDC h = (HDC)hdc;
        RECT r = rect(p);
        auto side = [&](const border& s, RECT q) {
            if (s.width > 0 && s.style != border_style_none && s.style != border_style_hidden && s.color.alpha >= 16)
                fill(h, q, rgb(s.color));
        };
        RECT t = { r.left, r.top, r.right, r.top + R(b.top.width) }, d = { r.left, r.bottom - R(b.bottom.width), r.right, r.bottom };
        RECT l = { r.left, r.top, r.left + R(b.left.width), r.bottom }, g = { r.right - R(b.right.width), r.top, r.right, r.bottom };
        side(b.top, t); side(b.bottom, d); side(b.left, l); side(b.right, g);
    }
    void set_caption(const char* c) override { title = c ? c : ""; }
    void set_base_url(const char* b) override { if (b && *b) base = absolute(b, NULL); }
    void link(const std::shared_ptr<document>&, const element::ptr&) override {}
    void on_anchor_click(const char* u, const element::ptr&) override { if (u) clicked = u; }
    void on_mouse_event(const element::ptr&, litehtml::mouse_event) override {}
    void set_cursor(const char* c) override { pending_cursor = c ? c : ""; }
    void transform_text(litehtml::string& text, text_transform tt) override {
        std::wstring w = widen(text.c_str());
        if (w.empty()) return;
        if (tt == text_transform_uppercase) CharUpperBuffW(&w[0], (DWORD)w.size());
        else if (tt == text_transform_lowercase) CharLowerBuffW(&w[0], (DWORD)w.size());
        else if (tt == text_transform_capitalize) CharUpperBuffW(&w[0], 1);
        text = narrow(w);
    }
    void import_css(litehtml::string& text, const litehtml::string& u, litehtml::string& baseurl) override {
        std::string full = resource(u.c_str(), baseurl.c_str());
        Response r = http_get(full);
        if (r.error.empty() && r.status == 200 && r.body.size() < 512 * 1024) text = r.body;
        baseurl = r.url.empty() ? full : r.url;
    }
    void set_clip(const position& p, const border_radiuses&) override {
        if (!paint_dc) return;
        SaveDC(paint_dc);
        RECT r = rect(p);
        IntersectClipRect(paint_dc, r.left, r.top, r.right, r.bottom);
    }
    void del_clip() override { if (paint_dc) RestoreDC(paint_dc, -1); }
    bool on_element_click(const element::ptr& el) override {
        if (!script || !script->has_click(el)) return false;
        script_target = el;        // run after litehtml has finished walking the tree
        return true;
    }
    void get_viewport(position& v) const override { v = position(0, 0, (float)view_w, (float)view_h); }
    element::ptr create_element(const char*, const string_map&, const std::shared_ptr<document>&) override { return nullptr; }
    void get_media_features(media_features& m) const override {
        m.type = media_type_screen;
        m.width = (float)view_w; m.height = (float)view_h;
        m.device_width = (float)GetSystemMetrics(SM_CXSCREEN); m.device_height = (float)GetSystemMetrics(SM_CYSCREEN);
        m.color = 8; m.resolution = 96;
    }
    void get_language(litehtml::string& l, litehtml::string& c) const override { l = "en"; c = ""; }
};

enum { ID_BACK = 100, ID_FWD, ID_RELOAD, ID_GO, ID_ADDR };
static const int BAR = 30, STATUS = 20;
static const UINT WM_PAGE = WM_APP + 1;

static HWND g_main, g_view, g_addr, g_status, g_buttons[4];
static Page* g_page;
static bool g_loading;
static std::vector<std::string> g_history;
static int g_pos = -1, g_sx, g_sy;

static std::string esc(const std::string& s) {
    std::string o;
    for (char c : s) { if (c == '<') o += "&lt;"; else if (c == '&') o += "&amp;"; else if (c == '"') o += "&quot;"; else o += c; }
    return o;
}

struct Job { Page* page; HWND notify; };

static const char SEARCH[] = "https://html.duckduckgo.com/html/?q=";

static std::string url_encode(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (isalnum(c) && c < 128) o += c;
        else if (c == '-' || c == '_' || c == '.') o += c;
        else if (c == ' ') o += '+';
        else { char h[4]; wsprintfA(h, "%%%02X", c); o += h; }
    }
    return o;
}
static std::string url_decode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
            o += (char)strtol(s.substr(i + 1, 2).c_str(), NULL, 16); i += 2;
        } else o += s[i];
    }
    return o;
}
// value of a query parameter, still encoded
static std::string param(const std::string& url, const char* name) {
    std::string key = std::string(name) + "=";
    for (size_t p = url.find('?'); p != std::string::npos; p = url.find('&', p + 1))
        if (url.compare(p + 1, key.size(), key) == 0) {
            size_t b = p + 1 + key.size(), e = url.find_first_of("&#", b);
            return url.substr(b, e == std::string::npos ? std::string::npos : e - b);
        }
    return "";
}
static bool is_google_search(const std::string& url) {
    size_t a = url.find("://"); if (a == std::string::npos) return false;
    size_t b = url.find('/', a + 3); if (b == std::string::npos) return false;
    std::string host = url.substr(a + 3, b - a - 3);
    if (host.compare(0, 4, "www.") == 0) host.erase(0, 4);
    return host.compare(0, 7, "google.") == 0 && url.compare(b, 7, "/search") == 0;
}

static void build(Page* p) {
    Response r;
    if (p->url == "about:home") {
        r.url = p->url; r.type = "text/html"; r.charset = "utf-8";
        r.body = "<title>NTBrowser</title><body style='font-family:sans-serif;margin:24px'><h1>NTBrowser 0.3</h1>"
                 "<p>TLS 1.2 / 1.3 on Windows NT 4.0. Type an address or search words above and press Enter.</p><ul>"
                 "<li><a href='https://example.com/'>example.com</a></li>"
                 "<li><a href='https://www.howsmyssl.com/'>TLS check: howsmyssl.com</a></li>"
                 "<li><a href='http://frogfind.com/'>FrogFind (simplified web search)</a></li></ul></body>";
    } else if (is_google_search(p->url)) {
        std::string q = param(p->url, "q");
        r.url = p->url; r.type = "text/html"; r.charset = "utf-8";
        r.body = "<title>Google</title><body style='font-family:sans-serif;margin:24px'><h2>Google Search needs JavaScript</h2>"
                 "<p>Its scripts need a full modern browser, so Google results cannot be shown here.</p>"
                 "<p><a href=\"" + esc(SEARCH + q) + "\">Run the same search on DuckDuckGo</a></p></body>";
    } else r = http_get(p->url);
    p->security = r.security;
    if (!r.url.empty()) p->url = r.url;
    p->base = p->url;
    std::string html; encoding enc = encoding::null;
    if (!r.error.empty()) {
        html = "<body style='font-family:sans-serif'><h2>Cannot open page</h2><p>" + esc(r.error) + "</p><p>" + esc(p->url) + "</p>";
        enc = encoding::utf_8; p->security.clear();
    } else if (r.type.compare(0, 6, "image/") == 0) {
        html = "<img src=\"" + esc(p->url) + "\">";
    } else if (r.type.empty() || r.type == "text/html" || r.type == "application/xhtml+xml") {
        html = r.body;
        if (!r.charset.empty()) enc = get_encoding(r.charset);
    } else if (r.type.compare(0, 5, "text/") == 0 || r.type == "application/json") {
        html = "<pre>" + esc(r.body) + "</pre>";
        if (!r.charset.empty()) enc = get_encoding(r.charset);
    } else html = "<p>This file type cannot be displayed: " + esc(r.type) + "</p>";
    if (html.size() > 2 * 1024 * 1024) html.resize(2 * 1024 * 1024);
    std::vector<Script::Source> scripts;
    if (r.error.empty() && p->url != "about:home") scripts = Script::extract(html);
    p->doc = document::createFromString(estring(html, enc), p);
    p->doc->render((float)p->view_w);
    p->script.reset(new Script(p->doc, p->url, &p->title));
    p->script->run(scripts, [p](const std::string& src) -> std::string {
        Response js = http_get(p->resource(src.c_str(), NULL));
        return js.error.empty() && js.status == 200 && js.body.size() < 1024 * 1024 ? js.body : std::string();
    });
    p->doc->render((float)p->view_w);
    p->loaded = true;
}

static unsigned __stdcall worker(void* a) {
    Job* j = (Job*)a;
    try { build(j->page); }
    catch (...) { j->page->error = "Out of memory or unreadable page"; }
    PostMessageW(j->notify, WM_PAGE, 0, (LPARAM)j->page);
    delete j;
    return 0;
}

static void set_status(const std::string& s) { SetWindowTextW(g_status, widen(s.c_str()).c_str()); }

static void navigate(std::string u, bool history = true) {
    if (g_loading) return;
    while (!u.empty() && u[0] == ' ') u.erase(0, 1);
    while (!u.empty() && u.back() == ' ') u.pop_back();
    if (u.empty()) return;
    if (u.find("://") == std::string::npos && u.compare(0, 6, "about:")) {
        // words, or anything without a dot, are a search query
        bool query = u.find(' ') != std::string::npos ||
                     (u.find('.') == std::string::npos && u.compare(0, 9, "localhost") != 0);
        u = query ? SEARCH + url_encode(u) : "https://" + u;
    }
    if (history) { g_history.resize(g_pos + 1); g_history.push_back(u); g_pos++; }
    Page* p = new Page();
    p->url = u;
    size_t hash = u.find('#'); if (hash != std::string::npos) p->anchor = u.substr(hash + 1);
    RECT rc; GetClientRect(g_view, &rc); p->view_w = std::max(100L, rc.right); p->view_h = std::max(100L, rc.bottom);
    g_loading = true;
    SetWindowTextW(g_addr, widen(u.c_str()).c_str());
    set_status("Loading " + u + " ...");
    unsigned id;
    HANDLE t = (HANDLE)_beginthreadex(NULL, 4 * 1024 * 1024, worker, new Job{ p, g_main }, 0, &id);
    if (t) CloseHandle(t); else { g_loading = false; delete p; set_status("Cannot start thread"); }
}

static void update_scroll() {
    if (!g_page || !g_page->doc) return;
    for (int pass = 0; pass < 2; pass++) {
        RECT rc; GetClientRect(g_view, &rc);
        int w = R(g_page->doc->width()), h = R(g_page->doc->height());
        g_sx = std::max(0, std::min(g_sx, w - (int)rc.right));
        g_sy = std::max(0, std::min(g_sy, h - (int)rc.bottom));
        SCROLLINFO si = { sizeof si, SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL, 0, std::max(0, h - 1), (UINT)rc.bottom, g_sy, 0 };
        SetScrollInfo(g_view, SB_VERT, &si, TRUE);
        si.nMax = std::max(0, w - 1); si.nPage = rc.right; si.nPos = g_sx;
        SetScrollInfo(g_view, SB_HORZ, &si, TRUE);
    }
    InvalidateRect(g_view, NULL, FALSE);
}
static void scroll_to(int x, int y) { g_sx = x; g_sy = y; update_scroll(); }

static void relayout() {
    if (!g_page || !g_page->doc) return;
    RECT rc; GetClientRect(g_view, &rc);
    g_page->view_w = std::max(100L, rc.right); g_page->view_h = std::max(100L, rc.bottom);
    g_page->doc->media_changed();
    g_page->doc->render((float)g_page->view_w);
    update_scroll();
}

static void goto_anchor(const std::string& name) {
    if (!g_page || !g_page->doc) return;
    if (name.empty()) { scroll_to(0, 0); return; }
    std::string safe;
    for (char c : name) if (c != '"' && c != '\\') safe += c;
    element::ptr e = g_page->doc->root()->select_one("[id=\"" + safe + "\"]");
    if (!e) e = g_page->doc->root()->select_one("[name=\"" + safe + "\"]");
    if (e) scroll_to(g_sx, R(e->get_placement().y));
}

static void script_changed() {
    SetWindowTextW(g_main, widen((g_page->title.empty() ? std::string("NTBrowser") : g_page->title + " - NTBrowser").c_str()).c_str());
    std::string m = g_page->script->message();
    if (!m.empty()) set_status(m);
    relayout();
}

static void follow_clicked() {
    if (!g_page) return;
    if (g_page->script_target) {
        element::ptr el = g_page->script_target;
        g_page->script_target.reset();
        g_page->script->click(el);
        script_changed();
    }
    if (g_page->clicked.empty()) return;
    std::string c = g_page->clicked; g_page->clicked.clear();
    if (c[0] == '#') { goto_anchor(c.substr(1)); return; }
    if (c.compare(0, 11, "javascript:") == 0) { g_page->script->eval_url(url_decode(c.substr(11))); script_changed(); return; }
    std::string u = g_page->absolute(c.c_str(), NULL);
    if (u.compare(0, 7, "http://") && u.compare(0, 8, "https://")) { set_status("Unsupported link: " + u); return; }
    // DuckDuckGo wraps every result in a redirect link: go straight to the target
    if (u.find("duckduckgo.com/l/?") != std::string::npos) {
        std::string target = url_decode(param(u, "uddg"));
        if (target.compare(0, 7, "http://") == 0 || target.compare(0, 8, "https://") == 0) u = target;
    }
    navigate(u);
}

static LRESULT CALLBACK ViewProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, std::max(1L, rc.right), std::max(1L, rc.bottom));
        HGDIOBJ old = SelectObject(mem, bmp);
        fill(mem, rc, RGB(255, 255, 255));
        if (g_page && g_page->doc) {
            position clip(0, 0, (float)rc.right, (float)rc.bottom);
            g_page->paint_dc = mem;
            g_page->doc->draw((uint_ptr)mem, (float)-g_sx, (float)-g_sy, &clip);
            g_page->paint_dc = NULL;
        }
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_VSCROLL: case WM_HSCROLL: {
        bool v = m == WM_VSCROLL;
        SCROLLINFO si = { sizeof si, SIF_ALL };
        GetScrollInfo(h, v ? SB_VERT : SB_HORZ, &si);
        int p = v ? g_sy : g_sx;
        switch (LOWORD(wp)) {
        case SB_LINEUP: p -= 30; break;
        case SB_LINEDOWN: p += 30; break;
        case SB_PAGEUP: p -= si.nPage; break;
        case SB_PAGEDOWN: p += si.nPage; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: p = si.nTrackPos; break;
        case SB_TOP: p = 0; break;
        case SB_BOTTOM: p = si.nMax; break;
        }
        if (v) scroll_to(g_sx, p); else scroll_to(p, g_sy);
        return 0;
    }
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: {
        if (m == WM_LBUTTONDOWN) SetFocus(h);
        if (!g_page || !g_page->doc) return 0;
        float cx = (float)GET_X_LPARAM(lp), cy = (float)GET_Y_LPARAM(lp), x = cx + g_sx, y = cy + g_sy;
        position::vector boxes;
        bool redraw = m == WM_MOUSEMOVE ? g_page->doc->on_mouse_over(x, y, cx, cy, boxes)
                    : m == WM_LBUTTONDOWN ? g_page->doc->on_lbutton_down(x, y, cx, cy, boxes)
                    : g_page->doc->on_lbutton_up(x, y, cx, cy, boxes);
        if (redraw) InvalidateRect(h, NULL, FALSE);
        SetCursor(LoadCursor(NULL, g_page->pending_cursor == "pointer" ? IDC_UPARROW : IDC_ARROW));
        if (m == WM_LBUTTONUP) follow_clicked();
        return 0;
    }
    case WM_KEYDOWN: {
        RECT rc; GetClientRect(h, &rc);
        if (wp == VK_UP) scroll_to(g_sx, g_sy - 30);
        else if (wp == VK_DOWN) scroll_to(g_sx, g_sy + 30);
        else if (wp == VK_LEFT) scroll_to(g_sx - 30, g_sy);
        else if (wp == VK_RIGHT) scroll_to(g_sx + 30, g_sy);
        else if (wp == VK_PRIOR) scroll_to(g_sx, g_sy - rc.bottom);
        else if (wp == VK_NEXT || wp == VK_SPACE) scroll_to(g_sx, g_sy + rc.bottom);
        else if (wp == VK_HOME) scroll_to(g_sx, 0);
        else if (wp == VK_END) scroll_to(g_sx, 0x3fffffff);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void history_step(int d) {
    if (g_loading || g_pos + d < 0 || g_pos + d >= (int)g_history.size()) return;
    g_pos += d;
    navigate(g_history[g_pos], false);
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_SIZE: {
        if (wp == SIZE_MINIMIZED) return 0;
        int w = LOWORD(lp), ht = HIWORD(lp);
        MoveWindow(g_buttons[0], 2, 3, 40, 24, TRUE);
        MoveWindow(g_buttons[1], 44, 3, 40, 24, TRUE);
        MoveWindow(g_buttons[2], 86, 3, 56, 24, TRUE);
        MoveWindow(g_addr, 146, 4, std::max(50, w - 146 - 46), 22, TRUE);
        MoveWindow(g_buttons[3], w - 42, 3, 40, 24, TRUE);
        MoveWindow(g_view, 0, BAR, w, std::max(0, ht - BAR - STATUS), TRUE);
        MoveWindow(g_status, 0, ht - STATUS, w, STATUS, TRUE);
        relayout();   // only touches the page already owned by the UI thread
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == ID_BACK) history_step(-1);
        else if (LOWORD(wp) == ID_FWD) history_step(1);
        else if (LOWORD(wp) == ID_RELOAD && g_pos >= 0) navigate(g_history[g_pos], false);
        else if (LOWORD(wp) == ID_GO) {
            wchar_t buf[4096]; GetWindowTextW(g_addr, buf, 4096);
            navigate(narrow(buf)); SetFocus(g_view);
        }
        return 0;
    case WM_MOUSEWHEEL:
        scroll_to(g_sx, g_sy - GET_WHEEL_DELTA_WPARAM(wp) * 90 / WHEEL_DELTA);
        return 0;
    case WM_SETFOCUS: SetFocus(g_view); return 0;
    case WM_PAGE: {
        Page* p = (Page*)lp;
        g_loading = false;
        if (!p->error.empty()) { set_status(p->error); delete p; return 0; }
        delete g_page;
        g_page = p;
        if (g_pos >= 0) g_history[g_pos] = p->url + (p->anchor.empty() ? "" : "#" + p->anchor);
        SetWindowTextW(g_addr, widen(g_history[g_pos].c_str()).c_str());
        SetWindowTextW(h, widen((p->title.empty() ? std::string("NTBrowser") : p->title + " - NTBrowser").c_str()).c_str());
        set_status(!p->security.empty() ? "Secure: " + p->security
                   : p->url.compare(0, 7, "http://") == 0 ? std::string("Not secure (plain HTTP)") : std::string("Done"));
        g_sx = g_sy = 0;
        relayout();
        if (!p->anchor.empty()) goto_anchor(p->anchor);
        if (p->script && !p->script->message().empty()) set_status(p->script->message());
        return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE, LPSTR cmd, int show) {
    std::string err;
    if (!net_init(err)) { MessageBoxA(NULL, err.c_str(), "NTBrowser", MB_ICONERROR); return 1; }
    WNDCLASSW wc = {};
    wc.hInstance = hi; wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpfnWndProc = MainProc; wc.lpszClassName = L"NTBrowser"; wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    RegisterClassW(&wc);
    wc.lpfnWndProc = ViewProc; wc.lpszClassName = L"NTView"; wc.hbrBackground = NULL; wc.hCursor = NULL;
    RegisterClassW(&wc);
    g_main = CreateWindowW(L"NTBrowser", L"NTBrowser", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                           CW_USEDEFAULT, CW_USEDEFAULT, 800, 600, NULL, NULL, hi, NULL);
    HFONT ui = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    auto child = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex) {
        HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, g_main, (HMENU)(INT_PTR)id, hi, NULL);
        SendMessageW(c, WM_SETFONT, (WPARAM)ui, FALSE);
        return c;
    };
    g_buttons[0] = child(L"BUTTON", L"<", BS_PUSHBUTTON, ID_BACK, 0);
    g_buttons[1] = child(L"BUTTON", L">", BS_PUSHBUTTON, ID_FWD, 0);
    g_buttons[2] = child(L"BUTTON", L"Reload", BS_PUSHBUTTON, ID_RELOAD, 0);
    g_addr = child(L"EDIT", L"", ES_AUTOHSCROLL, ID_ADDR, WS_EX_CLIENTEDGE);
    g_buttons[3] = child(L"BUTTON", L"Go", BS_PUSHBUTTON, ID_GO, 0);
    g_view = child(L"NTView", L"", WS_VSCROLL | WS_HSCROLL, 0, 0);
    g_status = child(L"STATIC", L"", SS_LEFTNOWORDWRAP | SS_NOPREFIX, 0, 0);
    ShowWindow(g_main, show);
    RECT rc; GetClientRect(g_main, &rc);
    SendMessageW(g_main, WM_SIZE, 0, MAKELPARAM(rc.right, rc.bottom));
    navigate(cmd && *cmd ? std::string(cmd) : std::string("about:home"));
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.hwnd == g_addr && msg.wParam == VK_RETURN) {
            SendMessageW(g_main, WM_COMMAND, ID_GO, 0); continue;
        }
        if (msg.message == WM_CHAR && msg.hwnd == g_addr && msg.wParam == VK_RETURN) continue;
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_F5) { SendMessageW(g_main, WM_COMMAND, ID_RELOAD, 0); continue; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_F6) { SetFocus(g_addr); SendMessageW(g_addr, EM_SETSEL, 0, -1); continue; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

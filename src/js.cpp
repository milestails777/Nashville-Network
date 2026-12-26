#include <windows.h>
#include <algorithm>
#include <litehtml/render_item.h>
#include "js.h"
extern "C" {
#include "quickjs.h"
}
using namespace litehtml;

static const char PRELUDE[] = R"JS(
(function (g, url) {
  var listeners = {}, ready = [], timers = [], cache = {}, classLists = {};
  function q(s) { return String(s).replace(/["\\]/g, ''); }
  function esc(s) { return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;'); }
  function classTokens(h) { return String(__attr(h, 'class') || '').match(/\S+/g) || []; }
  function classList(h) {
    return classLists[h] || (classLists[h] = {
      add: function () {
        var current = classTokens(h);
        for (var i = 0; i < arguments.length; i++) {
          var token = String(arguments[i]);
          if (current.indexOf(token) < 0) current.push(token);
        }
        __setattr(h, 'class', current.join(' '));
      },
      remove: function () {
        var current = classTokens(h);
        for (var i = 0; i < arguments.length; i++) {
          var index = current.indexOf(String(arguments[i]));
          if (index >= 0) current.splice(index, 1);
        }
        __setattr(h, 'class', current.join(' '));
      },
      contains: function (token) { return classTokens(h).indexOf(String(token)) >= 0; },
      toggle: function (token, force) {
        token = String(token);
        var current = classTokens(h), index = current.indexOf(token);
        var add = arguments.length > 1 ? !!force : index < 0;
        if (add && index < 0) current.push(token);
        else if (!add && index >= 0) current.splice(index, 1);
        __setattr(h, 'class', current.join(' '));
        return add;
      },
      item: function (index) { return classTokens(h)[index] || null; },
      get length() { return classTokens(h).length; },
      get value() { return String(__attr(h, 'class') || ''); },
      set value(v) { __setattr(h, 'class', String(v)); },
      toString: function () { return String(__attr(h, 'class') || ''); }
    });
  }
  function Element() {}
  Element.prototype.matches = function (s) { return all(String(s)).indexOf(this) !== -1; };
  g.Element = Element;
  function wrap(h) {
    if (h < 0) return null;
    if (cache[h]) return cache[h];
    var el = {
      get innerHTML() { return __text(h); }, set innerHTML(v) { __html(h, String(v)); },
      get textContent() { return __text(h); }, set textContent(v) { __html(h, esc(v)); },
      get innerText() { return __text(h); }, set innerText(v) { __html(h, esc(v)); },
      getAttribute: function (n) { return __attr(h, n); },
      setAttribute: function (n, v) { __setattr(h, n, String(v)); },
      get id() { return __attr(h, 'id') || ''; },
      get className() { return String(__attr(h, 'class') || ''); },
      set className(v) { __setattr(h, 'class', String(v)); },
      get classList() { return classList(h); },
      get tagName() { return __tag(h).toUpperCase(); },
      addEventListener: function (t, f) { if (t === 'click') (listeners[h] = listeners[h] || []).push(f); },
      set onclick(f) { listeners[h] = [f]; }
    };
    Object.setPrototypeOf(el, Element.prototype);
    return cache[h] = el;
  }
  function one(s) { return wrap(__find(String(s))); }
  function all(s) { return __findall(String(s)).map(wrap); }
  function later(t, f) { if (t === 'load' || t === 'DOMContentLoaded') ready.push(f); }
  g.window = g.self = g.top = g.parent = g;
  var m = /^([a-z]+:)\/\/([^\/?#]*)([^?#]*)(\?[^#]*)?(#.*)?$/.exec(url) || [url, '', '', url];
  var loc = { protocol: m[1], host: m[2], hostname: m[2].split(':')[0], pathname: m[3] || '/',
              search: m[4] || '', hash: m[5] || '', toString: function () { return url; } };
  Object.defineProperty(loc, 'href', { get: function () { return url; }, set: function (v) { __go(String(v)); } });
  loc.assign = loc.replace = function (v) { __go(String(v)); };
  Object.defineProperty(g, 'location', { get: function () { return loc; }, set: function (v) { __go(String(v)); } });
  g.navigator = { userAgent: 'Mozilla/4.0 (compatible; NTBrowser/0.3; Windows NT 4.0)', language: 'en', platform: 'Win32' };
  g.document = {
    write: function () { __write(Array.prototype.join.call(arguments, '')); },
    writeln: function () { __write(Array.prototype.join.call(arguments, '') + '\n'); },
    getElementById: function (i) { return one('[id="' + q(i) + '"]'); },
    getElementsByTagName: function (t) { return all(t); },
    getElementsByClassName: function (c) { return all('.' + c); },
    querySelector: one, querySelectorAll: all,
    get body() { return one('body'); }, get documentElement() { return one('html'); },
    get title() { return __title(); }, set title(v) { __title(String(v)); },
    get location() { return loc; }, readyState: 'loading', URL: url,
    addEventListener: later
  };
  g.addEventListener = later;
  g.alert = function (s) { __alert(String(s)); };
  g.console = { log: function () {}, info: function () {}, warn: function () {}, error: function () {}, debug: function () {} };
  g.setTimeout = function (f, ms) { if (typeof f === 'function' && !(ms > 5000)) timers.push(f); return timers.length; };
  g.clearTimeout = g.setInterval = g.clearInterval = function () {};
  // called by the host
  g.__finish = function () {
    g.document.readyState = 'complete';
    ready.splice(0).forEach(function (f) { f.call(g); });
    if (typeof g.onload === 'function') g.onload();
    for (var i = 0; i < timers.length && i < 100; i++) timers[i].call(g);
    timers.length = 0;
  };
  g.__has = function (h) { return !!(listeners[h] || __attr(h, 'onclick') !== null); };
  g.__click = function (h) {
    var el = wrap(h), a = __attr(h, 'onclick'), ev = { target: el, preventDefault: function () {}, stopPropagation: function () {} };
    if (a !== null) (new Function('event', a)).call(el, ev);
    (listeners[h] || []).forEach(function (f) { f.call(el, ev); });
  };
})
)JS";

std::vector<Script::Source> Script::extract(std::string& html) {
    std::vector<Source> list;
    std::string low = html, out;
    for (auto& c : low) if (c >= 'A' && c <= 'Z') c += 32;
    size_t pos = 0, total = 0;
    int slot = 0;
    while (pos < html.size()) {
        size_t s = low.find("<script", pos), c = low.find("<!--", pos);
        if (c < s) {                                    // copy comments untouched
            size_t e = low.find("-->", c + 4);
            e = e == std::string::npos ? low.size() : e + 3;
            out.append(html, pos, e - pos); pos = e; continue;
        }
        if (s == std::string::npos) break;
        size_t gt = low.find('>', s);
        if (gt == std::string::npos) break;
        size_t end = low.find("</script", gt);
        size_t after = end == std::string::npos ? std::string::npos : low.find('>', end);
        if (end == std::string::npos || after == std::string::npos) break;
        out.append(html, pos, s - pos);
        std::string tag = html.substr(s + 7, gt - s - 7), ltag = low.substr(s + 7, gt - s - 7);
        auto attr = [&](const char* name) -> std::string {
            for (size_t a = ltag.find(name); a != std::string::npos; a = ltag.find(name, a + 1)) {
                if (a && !isspace((unsigned char)ltag[a - 1])) continue;
                size_t v = a + strlen(name);
                while (v < tag.size() && isspace((unsigned char)tag[v])) v++;
                if (v >= tag.size() || tag[v] != '=') continue;
                v++;
                while (v < tag.size() && isspace((unsigned char)tag[v])) v++;
                if (v >= tag.size()) return "";
                char quote = tag[v] == '"' || tag[v] == '\'' ? tag[v++] : 0;
                size_t e = v;
                while (e < tag.size() && (quote ? tag[e] != quote : !isspace((unsigned char)tag[e]))) e++;
                return tag.substr(v, e - v);
            }
            return "";
        };
        std::string type = attr("type");
        for (auto& ch : type) ch = (char)tolower((unsigned char)ch);
        Source src = { html.substr(gt + 1, end - gt - 1), attr("src"), -1 };
        total += src.code.size();
        if ((type.empty() || type.find("javascript") != std::string::npos) && list.size() < 40 && total < 1024 * 1024) {
            if (src.code.find("document.write") != std::string::npos) {
                src.slot = slot++;
                out += "<span id=\"__ntjs" + std::to_string(src.slot) + "\"></span>";
            }
            list.push_back(src);
        }
        pos = after + 1;
    }
    out.append(html, std::min(pos, html.size()), std::string::npos);
    html.swap(out);
    return list;
}

static Script* host(JSContext* c) { return (Script*)JS_GetContextOpaque(c); }
static std::string str(JSContext* c, JSValueConst v) {
    size_t n; const char* s = JS_ToCStringLen(c, &n, v);
    if (!s) { JS_FreeValue(c, JS_GetException(c)); return ""; }
    std::string r(s, n); JS_FreeCString(c, s); return r;
}
static element::ptr elem(JSContext* c, JSValueConst v) {
    int i = -1; JS_ToInt32(c, &i, v);
    Script* s = host(c);
    return i >= 0 && i < (int)s->handles.size() ? s->handles[i] : nullptr;
}
static JSValue js_string(JSContext* c, const std::string& s) { return JS_NewStringLen(c, s.data(), s.size()); }

enum { F_FIND, F_FINDALL, F_HTML, F_TEXT, F_ATTR, F_SETATTR, F_TAG, F_TITLE, F_ALERT, F_WRITE, F_GO };

static JSValue bridge(JSContext* c, JSValueConst, int argc, JSValueConst* argv, int magic) {
    Script* s = host(c);
    JSValueConst a = argv[0], b = argc > 1 ? argv[1] : JS_UNDEFINED;
    switch (magic) {
    case F_FIND: return JS_NewInt32(c, s->handle(s->doc->root()->select_one(str(c, a))));
    case F_FINDALL: {
        JSValue arr = JS_NewArray(c); uint32_t i = 0;
        for (auto& e : s->doc->root()->select_all(str(c, a))) {
            if (i >= 500) break;
            JS_SetPropertyUint32(c, arr, i++, JS_NewInt32(c, s->handle(e)));
        }
        return arr;
    }
    case F_HTML:
        if (element::ptr e = elem(c, a)) {
            std::string html = str(c, b);
            if (e->get_render_item() && html.size() < 256 * 1024)     // hidden elements are left alone
                s->doc->append_children_from_string(*e, html.c_str(), true);
        }
        return JS_UNDEFINED;
    case F_TEXT: { std::string t; if (element::ptr e = elem(c, a)) e->get_text(t); return js_string(c, t); }
    case F_ATTR: {
        element::ptr e = elem(c, a);
        const char* v = e ? e->get_attr(str(c, b).c_str()) : nullptr;
        return v ? JS_NewString(c, v) : JS_NULL;
    }
    case F_SETATTR:
        if (element::ptr e = elem(c, a)) e->set_attr(str(c, b).c_str(), str(c, argc > 2 ? argv[2] : JS_UNDEFINED).c_str());
        return JS_UNDEFINED;
    case F_TAG: { element::ptr e = elem(c, a); return JS_NewString(c, e ? e->get_tagName() : ""); }
    case F_TITLE:
        if (JS_IsString(a)) *s->title = str(c, a);
        return js_string(c, *s->title);
    case F_ALERT: s->alert = str(c, a).substr(0, 500); return JS_UNDEFINED;
    case F_WRITE: if (s->written.size() < 256 * 1024) s->written += str(c, a); return JS_UNDEFINED;
    case F_GO: return JS_UNDEFINED;     // script-driven navigation is not followed in this version
    }
    return JS_UNDEFINED;
}

int Script::handle(const element::ptr& e) {
    if (!e) return -1;
    auto it = std::find(handles.begin(), handles.end(), e);
    if (it != handles.end()) return (int)(it - handles.begin());
    if (handles.size() >= 4096) return -1;
    handles.push_back(e);
    return (int)handles.size() - 1;
}
int Script::interrupt(JSRuntime*, void* self) { return (long)(GetTickCount() - ((Script*)self)->deadline) > 0; }
void Script::start(unsigned ms) { deadline = GetTickCount() + ms; JS_UpdateStackTop(rt); }

Script::Script(document::ptr d, const std::string& url, std::string* t) : doc(d), title(t) {
    rt = JS_NewRuntime();
    JS_SetMemoryLimit(rt, 32 * 1024 * 1024);
    JS_SetMaxStackSize(rt, 768 * 1024);
    JS_SetInterruptHandler(rt, interrupt, this);
    ctx = JS_NewContext(rt);
    JS_SetContextOpaque(ctx, this);
    static const struct { const char* name; int id; } F[] = {
        {"__find", F_FIND}, {"__findall", F_FINDALL}, {"__html", F_HTML}, {"__text", F_TEXT}, {"__attr", F_ATTR},
        {"__setattr", F_SETATTR}, {"__tag", F_TAG}, {"__title", F_TITLE}, {"__alert", F_ALERT},
        {"__write", F_WRITE}, {"__go", F_GO}};
    JSValue g = JS_GetGlobalObject(ctx);
    for (auto& f : F)
        JS_SetPropertyStr(ctx, g, f.name, JS_NewCFunctionMagic(ctx, bridge, f.name, 3, JS_CFUNC_generic_magic, f.id));
    start(2000);
    JSValue fn = JS_Eval(ctx, PRELUDE, sizeof(PRELUDE) - 1, "prelude", JS_EVAL_TYPE_GLOBAL);
    JSValue args[2] = { g, js_string(ctx, url) };
    JSValue r = JS_Call(ctx, fn, JS_UNDEFINED, 2, args);
    if (JS_IsException(r)) JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, r); JS_FreeValue(ctx, args[1]); JS_FreeValue(ctx, fn); JS_FreeValue(ctx, g);
}
Script::~Script() { handles.clear(); JS_FreeContext(ctx); JS_FreeRuntime(rt); }

std::string Script::eval(const std::string& code, const char* name) {
    JSValue r = JS_Eval(ctx, code.c_str(), code.size(), name, JS_EVAL_TYPE_GLOBAL);
    std::string result;
    if (JS_IsException(r)) {
        JSValue e = JS_GetException(ctx);
        errors++; error = str(ctx, e).substr(0, 200);
        JS_FreeValue(ctx, e);
    } else result = str(ctx, r);
    JS_FreeValue(ctx, r);
    return result;
}
void Script::flush() {      // run promise jobs
    JSContext* c;
    for (int i = 0; i < 1000; i++) {
        int r = JS_ExecutePendingJob(rt, &c);
        if (r == 0) break;
        if (r < 0) { JSValue e = JS_GetException(c); errors++; error = str(c, e).substr(0, 200); JS_FreeValue(c, e); }
    }
}

void Script::run(const std::vector<Source>& list, const std::function<std::string(const std::string&)>& fetch) {
    unsigned budget = 4000;           // script time only; downloads are not counted
    for (auto& s : list) {
        std::string code = s.src.empty() ? s.code : fetch(s.src);
        written.clear();
        unsigned t0 = GetTickCount();
        start(budget);
        eval(code, s.src.empty() ? "inline" : s.src.c_str());
        flush();
        unsigned used = GetTickCount() - t0;
        budget = used < budget ? budget - used : 1;
        if (!written.empty()) {
            element::ptr at = s.slot >= 0 ? doc->root()->select_one("[id=\"__ntjs" + std::to_string(s.slot) + "\"]") : nullptr;
            if (!at) at = doc->root()->select_one("body");
            if (at && at->get_render_item()) doc->append_children_from_string(*at, written.c_str(), false);
        }
    }
    start(budget > 500 ? budget : 500);
    eval("__finish()", "load");
    flush();
}

bool Script::has_click(const element::ptr& el) {
    int h = handle(el);
    if (h < 0) return false;
    start(500);
    return eval("__has(" + std::to_string(h) + ")", "has") == "true";
}
void Script::click(const element::ptr& el) {
    int h = handle(el);
    if (h < 0) return;
    start(2000); written.clear();
    eval("__click(" + std::to_string(h) + ")", "click");
    flush();
}
void Script::eval_url(const std::string& code) { start(2000); eval(code, "url"); flush(); }
std::string Script::message() const {
    if (!alert.empty()) return "Script message: " + alert;
    if (errors) return std::to_string(errors) + " script error(s): " + error;
    return "";
}

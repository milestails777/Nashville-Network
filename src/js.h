#pragma once
#include <string>
#include <vector>
#include <functional>
#include <litehtml.h>

struct JSRuntime;
struct JSContext;

// Minimal page scripting on top of QuickJS.
class Script {
public:
    struct Source { std::string code, src; int slot; };
    // Removes <script> elements from html; those using document.write leave a placeholder.
    static std::vector<Source> extract(std::string& html);

    Script(litehtml::document::ptr doc, const std::string& url, std::string* title);
    ~Script();
    void run(const std::vector<Source>& list, const std::function<std::string(const std::string&)>& fetch);
    bool has_click(const litehtml::element::ptr& el);
    void click(const litehtml::element::ptr& el);
    void eval_url(const std::string& code);      // javascript: links
    std::string message() const;                 // last alert or error

    // used by the native bridge
    litehtml::document::ptr doc;
    std::string* title;
    std::vector<litehtml::element::ptr> handles;
    std::string alert, error, written;
    int errors = 0;
    int handle(const litehtml::element::ptr& e);
private:
    JSRuntime* rt;
    JSContext* ctx;
    unsigned long deadline = 0;
    std::string eval(const std::string& code, const char* name);
    void flush();
    void start(unsigned ms);
    static int interrupt(JSRuntime*, void* self);
};

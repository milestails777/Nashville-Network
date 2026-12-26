// HTTP/1.1 over Winsock, TLS 1.2/1.3 via mbedTLS. No dependency on SChannel/WinInet.
#include <winsock2.h>
#include <windows.h>
#include <wincrypt.h>
#include <ctime>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <mbedtls/ssl.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/error.h>
#include <psa/crypto.h>
#include <litehtml.h>
#include <litehtml/url.h>
#include "net.h"
#include "cacert.h"

extern "C" int mbedtls_hardware_poll(void*, unsigned char* out, size_t len, size_t* olen) {
    HCRYPTPROV p;
    *olen = 0;
    if (!CryptAcquireContextA(&p, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) return -0x003C;
    BOOL ok = CryptGenRandom(p, (DWORD)len, out);
    CryptReleaseContext(p, 0);
    if (!ok) return -0x003C;
    *olen = len;
    return 0;
}
extern "C" struct tm* mbedtls_platform_gmtime_r(const time_t* t, struct tm* buf) {
    struct tm* r = gmtime(t);          // msvcrt gmtime uses per-thread storage
    if (!r) return NULL;
    *buf = *r;
    return buf;
}

static mbedtls_entropy_context g_entropy;
static mbedtls_ctr_drbg_context g_rng;
static mbedtls_x509_crt g_ca;
static mbedtls_ssl_config g_conf;

bool net_init(std::string& err) {
    WSADATA w;
    if (WSAStartup(MAKEWORD(1, 1), &w)) { err = "Winsock init failed"; return false; }
    mbedtls_entropy_init(&g_entropy);
    mbedtls_ctr_drbg_init(&g_rng);
    mbedtls_x509_crt_init(&g_ca);
    mbedtls_ssl_config_init(&g_conf);
    if (psa_crypto_init() != PSA_SUCCESS ||
        mbedtls_ctr_drbg_seed(&g_rng, mbedtls_entropy_func, &g_entropy, NULL, 0) ||
        mbedtls_ssl_config_defaults(&g_conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT)) {
        err = "TLS init failed"; return false;
    }
    if (mbedtls_x509_crt_parse(&g_ca, CACERT, sizeof(CACERT)) < 0) { err = "Root certificates failed to load"; return false; }
    // Optional user-supplied roots: cacert.pem next to the .exe
    char path[MAX_PATH + 16];
    DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
    while (n && path[n - 1] != '\\') n--;
    strcpy(path + n, "cacert.pem");
    if (FILE* f = fopen(path, "rb")) {
        std::string pem; char b[4096]; size_t r;
        while ((r = fread(b, 1, sizeof b, f)) > 0) pem.append(b, r);
        fclose(f);
        mbedtls_x509_crt_parse(&g_ca, (const unsigned char*)pem.c_str(), pem.size() + 1);
    }
    mbedtls_ssl_conf_authmode(&g_conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&g_conf, &g_ca, NULL);
    mbedtls_ssl_conf_rng(&g_conf, mbedtls_ctr_drbg_random, &g_rng);
    mbedtls_ssl_conf_min_tls_version(&g_conf, MBEDTLS_SSL_VERSION_TLS1_2);
    static const char* alpn[] = { "http/1.1", NULL };
    mbedtls_ssl_conf_alpn_protocols(&g_conf, alpn);
    return true;
}

static int sock_send(void* c, const unsigned char* b, size_t n) {
    int r = send(*(SOCKET*)c, (const char*)b, (int)n, 0);
    return r < 0 ? -0x004E : r;
}
static int sock_recv(void* c, unsigned char* b, size_t n) {
    int r = recv(*(SOCKET*)c, (char*)b, (int)n, 0);
    return r < 0 ? -0x004C : r;
}

struct Conn {
    SOCKET s = INVALID_SOCKET;
    mbedtls_ssl_context ssl;
    bool tls = false;
    Conn() { mbedtls_ssl_init(&ssl); }
    ~Conn() { mbedtls_ssl_free(&ssl); if (s != INVALID_SOCKET) closesocket(s); }
    bool open(const std::string& host, int port, std::string& err) {
        unsigned long ip = inet_addr(host.c_str());
        in_addr addrs[8]; int count = 0;
        if (ip != INADDR_NONE) addrs[count++].s_addr = ip;
        else if (hostent* he = gethostbyname(host.c_str()))
            for (int i = 0; he->h_addr_list[i] && count < 8; i++) memcpy(&addrs[count++], he->h_addr_list[i], 4);
        if (!count) { err = "Host not found: " + host; return false; }
        for (int i = 0; i < count; i++) {
            s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons((u_short)port); a.sin_addr = addrs[i];
            if (connect(s, (sockaddr*)&a, sizeof a) == 0) break;
            closesocket(s); s = INVALID_SOCKET;
        }
        if (s == INVALID_SOCKET) { err = "Cannot connect to " + host; return false; }
        int ms = 20000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char*)&ms, sizeof ms);
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char*)&ms, sizeof ms);
        return true;
    }
    bool handshake(const std::string& host, std::string& security, std::string& err) {
        int r = mbedtls_ssl_setup(&ssl, &g_conf);
        if (!r) r = mbedtls_ssl_set_hostname(&ssl, host.c_str());
        if (!r) {
            mbedtls_ssl_set_bio(&ssl, &s, sock_send, sock_recv, NULL);
            do r = mbedtls_ssl_handshake(&ssl);
            while (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE);
        }
        if (r) {
            char m[512] = ""; uint32_t flags = mbedtls_ssl_get_verify_result(&ssl);
            if (flags && flags != 0xFFFFFFFFu) mbedtls_x509_crt_verify_info(m, sizeof m, "", flags);
            else mbedtls_strerror(r, m, sizeof m);
            err = std::string("TLS error: ") + m + " (check that the system date is correct)";
            return false;
        }
        tls = true;
        security = std::string(mbedtls_ssl_get_version(&ssl)) + " " + mbedtls_ssl_get_ciphersuite(&ssl);
        return true;
    }
    bool write(const std::string& d) {
        size_t off = 0;
        while (off < d.size()) {
            const unsigned char* p = (const unsigned char*)d.data() + off;
            int r = tls ? mbedtls_ssl_write(&ssl, p, d.size() - off) : sock_send(&s, p, d.size() - off);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r <= 0) return false;
            off += r;
        }
        return true;
    }
    int read(unsigned char* b, size_t n) {
        if (!tls) return sock_recv(&s, b, n);
        for (;;) {
            int r = mbedtls_ssl_read(&ssl, b, n);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE ||
                r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
            return r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY ? 0 : r;
        }
    }
};

static std::string lower(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c += 32;
    return s;
}

// returns false if the chunked stream is incomplete
static bool dechunk(const std::string& in, std::string& out) {
    size_t p = 0;
    for (;;) {
        size_t e = in.find("\r\n", p);
        if (e == std::string::npos) return false;
        unsigned long n = strtoul(in.c_str() + p, NULL, 16);
        if (!n) return true;
        p = e + 2;
        if (n > in.size() - p) return false;
        out.append(in, p, n);
        p += n + 2;
        if (p > in.size()) return false;
    }
}

static const size_t LIMIT = 16u * 1024 * 1024;

Response http_get(std::string url) {
    Response res;
    for (int hop = 0; hop < 10; hop++) {
        res = Response();
        url = url.substr(0, url.find('#'));
        res.url = url;
        bool https = lower(url.substr(0, 8)) == "https://";
        if (!https && lower(url.substr(0, 7)) != "http://") { res.error = "Unsupported address: " + url; return res; }
        std::string rest = url.substr(https ? 8 : 7);
        size_t slash = rest.find_first_of("/?");
        std::string auth = rest.substr(0, slash), path = slash == std::string::npos ? "/" : rest.substr(slash);
        if (path[0] == '?') path = "/" + path;
        size_t at = auth.rfind('@'); if (at != std::string::npos) auth = auth.substr(at + 1);
        int port = https ? 443 : 80;
        std::string host = auth;
        size_t colon = auth.rfind(':');
        if (colon != std::string::npos) { host = auth.substr(0, colon); port = atoi(auth.c_str() + colon + 1); }
        std::string safe;
        for (unsigned char c : path) {
            if (c <= 32 || c >= 127) { char h[4]; wsprintfA(h, "%%%02X", c); safe += h; }
            else safe += c;
        }
        for (unsigned char c : auth)
            if (c <= 32 || c >= 127) { res.error = "Unsupported characters in host name (use punycode)"; return res; }

        Conn c;
        if (!c.open(host, port, res.error)) return res;
        if (https && !c.handshake(host, res.security, res.error)) return res;
        if (!c.write("GET " + safe + " HTTP/1.1\r\nHost: " + auth +
                     "\r\nUser-Agent: Mozilla/4.0 (compatible; NTBrowser/0.1; Windows NT 4.0)"
                     "\r\nAccept: text/html,*/*;q=0.8\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n")) {
            res.error = "Failed to send request"; return res;
        }
        std::string raw; unsigned char buf[8192]; int n;
        while ((n = c.read(buf, sizeof buf)) > 0) {
            raw.append((char*)buf, n);
            if (raw.size() > LIMIT) { res.error = "Response is larger than 16 MB"; return res; }
        }
        size_t he = raw.find("\r\n\r\n");
        if (he == std::string::npos || raw.compare(0, 5, "HTTP/")) { res.error = "Invalid or empty server response"; return res; }
        std::string head = raw.substr(0, he + 2), body = raw.substr(he + 4);
        res.status = atoi(head.c_str() + head.find(' ') + 1);
        std::string location, te; long length = -1;
        for (size_t p = head.find("\r\n") + 2; p < head.size();) {
            size_t e = head.find("\r\n", p), k = head.find(':', p);
            if (k < e) {
                std::string name = lower(head.substr(p, k - p)), val = head.substr(k + 1, e - k - 1);
                val.erase(0, val.find_first_not_of(" \t"));
                if (name == "location") location = val;
                else if (name == "transfer-encoding") te = lower(val);
                else if (name == "content-length") length = atol(val.c_str());
                else if (name == "content-type") {
                    res.type = lower(val.substr(0, val.find(';')));
                    size_t cs = lower(val).find("charset=");
                    if (cs != std::string::npos) {
                        res.charset = val.substr(cs + 8);
                        res.charset = res.charset.substr(0, res.charset.find(';'));
                        res.charset.erase(std::remove(res.charset.begin(), res.charset.end(), '"'), res.charset.end());
                    }
                }
            }
            p = e + 2;
        }
        if (res.status >= 300 && res.status < 400 && !location.empty()) {
            url = litehtml::resolve(litehtml::url(url), litehtml::url(location)).str();
            continue;
        }
        bool complete = true;
        if (te.find("chunked") != std::string::npos) complete = dechunk(body, res.body);
        else {
            if (length >= 0) { complete = body.size() >= (size_t)length; if (complete) body.resize(length); }
            else complete = n == 0;
            res.body.swap(body);
        }
        if (!complete) res.error = "Connection closed before the whole response arrived";
        return res;
    }
    res.error = "Too many redirects";
    return res;
}

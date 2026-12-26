#pragma once
#include <string>
struct Response {
    int status = 0;
    std::string url, type, charset, body, security, error;
};
bool net_init(std::string& err);
Response http_get(std::string url);

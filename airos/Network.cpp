#include "Engine.h"
#include <curl/curl.h>
#include <cstring>
#include <string_view>

using Bytes = std::vector<uint8_t>;

namespace {
size_t Write(char* data, size_t size, size_t count, void* cookie)
{
    auto& out = *static_cast<Bytes*>(cookie);
    size_t length = size * count;
    if (length > 16 * 1024 * 1024 - out.size())
        return 0;
    out.insert(out.end(), data, data + length);
    return length;
}

int Cancel(void* cookie, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return *static_cast<const std::atomic<bool>*>(cookie) ? 1 : 0;
}

// The catalog never follows redirects with credentials. Anonymous CDN
// requests can redirect, exclusively over TLS.
int Fetch(const char* url, const char* token, const char* form, Bytes& out,
    const std::atomic<bool>* cancel)
{
    auto c = curl_easy_init();
    if (!c)
        return 0;
    curl_slist* headers = nullptr;
    if (*token) {
        auto auth = std::string("Authorization: Bearer ") + token;
        headers = curl_slist_append(headers, auth.c_str());
        if (std::string_view(url).starts_with("https://openapi.tidal.com/"))
            headers = curl_slist_append(headers, "Accept: application/vnd.api+json");
        else
            headers = curl_slist_append(headers, "x-tidal-client-version: 2025.7.16");
    }
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Seaglass/0.6.0 (air/OS)");
    curl_easy_setopt(c, CURLOPT_CAINFO, "/boot/system/data/ssl/CARootCertificates.pem");
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, cancel ? 1L : 0L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 4L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, Write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
    if (*form)
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, form);
    if (cancel) {
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, Cancel);
        curl_easy_setopt(c, CURLOPT_XFERINFODATA, cancel);
    }
    auto rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    curl_slist_free_all(headers);
    if (rc != CURLE_OK)
        return 0;
    return code == 200 ? int(out.size()) : -int(code);
}
}

extern "C" int sg_https(
    const char* url, const char* token, const char* form, uint8_t* out, size_t max)
{
    Bytes buffer;
    int length = Fetch(url, token, form, buffer, nullptr);
    if (length <= 0)
        return length;
    if (size_t(length) > max)
        return 0;
    memcpy(out, buffer.data(), length);
    return length;
}

bool Fragment(const char* url, Bytes& bytes, const std::atomic<bool>& cancel)
{
    return Fetch(url, "", "", bytes, &cancel) > 0;
}

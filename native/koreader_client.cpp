#include "koreader_client.h"

#include <cstdlib>
#include <cstring>
#include <libgourou_common.h>
#include <unistd.h>

KoadeptHttpFn KoreaderDRMClient::httpCallback_ = nullptr;

std::string KoreaderDRMClient::sendHTTPRequest(const std::string& URL, const std::string& POSTData,
                                                const std::string& contentType,
                                                std::map<std::string, std::string>* responseHeaders,
                                                int fd, bool resume) {
    (void) resume; // Always fetched in one shot by the Lua side; see the fd handling below.
    if (!httpCallback_)
        EXCEPTION(gourou::CLIENT_GENERIC_EXCEPTION, "No HTTP callback registered");

    KoadeptHttpRequest req{};
    req.url = URL.c_str();
    req.post_data = POSTData.empty() ? nullptr : POSTData.data();
    req.post_len = (int) POSTData.size();
    req.content_type = contentType.empty() ? nullptr : contentType.c_str();

    KoadeptHttpResponse resp{};
    httpCallback_(&req, &resp);

    if (!resp.ok) {
        std::string message = resp.error[0] ? resp.error : "HTTP request failed";
        EXCEPTION(gourou::CLIENT_NETWORK_ERROR, message);
    }

    if (responseHeaders && resp.content_type[0]) (*responseHeaders)["Content-Type"] = resp.content_type;

    // libgourou opened (and lseek'd, if resuming) fd itself and closes it after this
    // returns; plain POSIX write() here, the same approach the Android/desktop builds use.
    if (fd != 0) {
        size_t written = 0;
        while (written < (size_t) resp.body_len) {
            ssize_t n = write(fd, resp.body + written, (size_t) resp.body_len - written);
            if (n <= 0) {
                free(resp.body);
                EXCEPTION(gourou::CLIENT_GENERIC_EXCEPTION, "write() to fd failed");
            }
            written += (size_t) n;
        }
        free(resp.body);
        return {};
    }

    std::string result = resp.body_len > 0 ? std::string(reinterpret_cast<char*>(resp.body), resp.body_len)
                                            : std::string();
    free(resp.body);
    return result;
}

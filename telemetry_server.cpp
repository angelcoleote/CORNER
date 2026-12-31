#include "telemetry_server.hpp"

#include <ws2tcpip.h>
#include <wincrypt.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace {
constexpr const char* kWsMagicGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
constexpr size_t kMaxHttpBodyBytes = 512 * 1024;

std::string toLowerCopy(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}
} // namespace

TelemetryServer::~TelemetryServer() {
    stop();
}

void TelemetryServer::setHttpHandler(HttpHandler handler) {
    std::lock_guard<std::mutex> lock(handlerMutex_);
    httpHandler_ = std::move(handler);
}

bool TelemetryServer::start(uint16_t port) {
    if (running_.load()) return true;

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return false;
    }

    listenSocket_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSocket_ == INVALID_SOCKET) {
        WSACleanup();
        return false;
    }

    int opt = 1;
    setsockopt(listenSocket_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    addr.sin_port = htons(port);

    if (bind(listenSocket_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(listenSocket_, SOMAXCONN) == SOCKET_ERROR) {
        closesocket(listenSocket_);
        listenSocket_ = INVALID_SOCKET;
        WSACleanup();
        return false;
    }

    running_.store(true);
    serverThread_ = std::thread(&TelemetryServer::acceptLoop, this);
    return true;
}

void TelemetryServer::stop() {
    if (!running_.exchange(false)) {
        return;
    }

    if (listenSocket_ != INVALID_SOCKET) {
        closesocket(listenSocket_);
        listenSocket_ = INVALID_SOCKET;
    }

    {
        std::lock_guard<std::mutex> lock(clientsMutex_);
        for (SOCKET s : clients_) {
            closesocket(s);
        }
        clients_.clear();
        clientCount_.store(0);
    }

    if (serverThread_.joinable()) {
        serverThread_.join();
    }

    WSACleanup();
}

bool TelemetryServer::hasClients() const {
    return clientCount_.load() > 0;
}

void TelemetryServer::acceptLoop() {
    while (running_.load()) {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(listenSocket_, &readSet);

        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 200000; // 200 ms

        int sel = select(0, &readSet, nullptr, nullptr, &tv);
        if (sel <= 0) {
            continue;
        }

        SOCKET client = accept(listenSocket_, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            continue;
        }

        // Desactivar algoritmo de Nagle para baja latencia en coordenadas
        int nodelay = 1;
        setsockopt(client, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));

        handleConnection(client);
    }
}

void TelemetryServer::handleConnection(SOCKET client) {
    DWORD timeoutMs = 1500;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

    std::string raw;
    char buf[4096];
    size_t headerEnd = std::string::npos;

    while (raw.size() < 65536) {
        int received = recv(client, buf, sizeof(buf), 0);
        if (received <= 0) {
            closesocket(client);
            return;
        }
        raw.append(buf, static_cast<size_t>(received));
        headerEnd = raw.find("\r\n\r\n");
        if (headerEnd != std::string::npos) {
            break;
        }
    }

    if (headerEnd == std::string::npos) {
        closesocket(client);
        return;
    }

    std::string headers = raw.substr(0, headerEnd);
    std::string lowerHeaders = toLowerCopy(headers);

    // ¿Es upgrade a WebSocket?
    if (lowerHeaders.find("upgrade: websocket") != std::string::npos) {
        if (!performHandshake(client, headers)) {
            closesocket(client);
            return;
        }
        std::lock_guard<std::mutex> lock(clientsMutex_);
        clients_.push_back(client);
        clientCount_.store(static_cast<int>(clients_.size()));
        return;
    }

    // Petición HTTP estándar (UI embebida y API REST local)
    size_t bodyStart = headerEnd + 4;
    size_t contentLength = 0;
    size_t clPos = lowerHeaders.find("content-length:");
    if (clPos != std::string::npos) {
        clPos += 15;
        while (clPos < lowerHeaders.size() && (lowerHeaders[clPos] == ' ' || lowerHeaders[clPos] == '\t')) {
            ++clPos;
        }
        contentLength = static_cast<size_t>(std::strtoul(lowerHeaders.c_str() + clPos, nullptr, 10));
        if (contentLength > kMaxHttpBodyBytes) {
            sendHttpResponse(client, {413, "Payload Too Large", "text/plain; charset=utf-8", "Payload too large"});
            closesocket(client);
            return;
        }
    }

    while (raw.size() - bodyStart < contentLength) {
        int received = recv(client, buf, sizeof(buf), 0);
        if (received <= 0) {
            break;
        }
        raw.append(buf, static_cast<size_t>(received));
    }

    std::string body = (raw.size() >= bodyStart + contentLength)
        ? raw.substr(bodyStart, contentLength)
        : raw.substr(bodyStart);

    std::istringstream firstLine(headers);
    std::string method;
    std::string target;
    firstLine >> method >> target;

    size_t qPos = target.find('?');
    if (qPos != std::string::npos) {
        target.resize(qPos);
    }

    if (method == "OPTIONS") {
        sendHttpResponse(client, {204, "No Content", "text/plain", ""});
        closesocket(client);
        return;
    }

    HttpHandler handlerCopy;
    {
        std::lock_guard<std::mutex> lock(handlerMutex_);
        handlerCopy = httpHandler_;
    }

    HttpResponse resp{404, "Not Found", "application/json; charset=utf-8", "{\"error\":\"not_found\"}"};
    if (handlerCopy) {
        resp = handlerCopy(method, target, body);
    }

    sendHttpResponse(client, resp);
    closesocket(client);
}

bool TelemetryServer::performHandshake(SOCKET client, const std::string& req) {
    std::string lower = toLowerCopy(req);
    size_t pos = lower.find("sec-websocket-key:");
    if (pos == std::string::npos) return false;

    pos += 18;
    while (pos < req.size() && (req[pos] == ' ' || req[pos] == '\t')) ++pos;
    size_t end = req.find_first_of("\r\n", pos);
    if (end == std::string::npos) return false;

    std::string clientKey = req.substr(pos, end - pos);
    std::string acceptKey = computeWebSocketAccept(clientKey);
    if (acceptKey.empty()) return false;

    std::string resp =
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: " + acceptKey + "\r\n\r\n";

    int sent = send(client, resp.data(), static_cast<int>(resp.size()), 0);
    return sent == static_cast<int>(resp.size());
}

void TelemetryServer::sendHttpResponse(SOCKET client, const HttpResponse& resp) {
    std::ostringstream hdr;
    hdr << "HTTP/1.1 " << resp.statusCode << " " << resp.statusText << "\r\n"
        << "Content-Type: " << resp.contentType << "\r\n"
        << "Content-Length: " << resp.body.size() << "\r\n"
        << "Cache-Control: no-store\r\n"
        << "Access-Control-Allow-Origin: *\r\n"
        << "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
        << "Access-Control-Allow-Headers: Content-Type\r\n"
        << "Connection: close\r\n\r\n";

    std::string headerStr = hdr.str();
    send(client, headerStr.data(), static_cast<int>(headerStr.size()), 0);

    size_t offset = 0;
    while (offset < resp.body.size()) {
        int sent = send(client, resp.body.data() + offset,
                        static_cast<int>(resp.body.size() - offset), 0);
        if (sent <= 0) break;
        offset += static_cast<size_t>(sent);
    }
}

std::string TelemetryServer::computeWebSocketAccept(const std::string& clientKey) {
    std::string combined = clientKey + kWsMagicGuid;

    HCRYPTPROV hProv = 0;
    HCRYPTHASH hHash = 0;
    if (!CryptAcquireContextA(&hProv, nullptr, nullptr, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) {
        return "";
    }

    std::string result;
    if (CryptCreateHash(hProv, CALG_SHA1, 0, 0, &hHash)) {
        if (CryptHashData(hHash, reinterpret_cast<const BYTE*>(combined.data()),
                          static_cast<DWORD>(combined.size()), 0)) {
            BYTE hash[20]{};
            DWORD hashLen = sizeof(hash);
            if (CryptGetHashParam(hHash, HP_HASHVAL, hash, &hashLen, 0)) {
                DWORD b64Len = 0;
                if (CryptBinaryToStringA(hash, hashLen, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                                         nullptr, &b64Len)) {
                    result.resize(b64Len);
                    if (CryptBinaryToStringA(hash, hashLen, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                                             result.data(), &b64Len)) {
                        if (!result.empty() && result.back() == '\0') {
                            result.pop_back();
                        }
                    } else {
                        result.clear();
                    }
                }
            }
        }
        CryptDestroyHash(hHash);
    }
    CryptReleaseContext(hProv, 0);
    return result;
}

bool TelemetryServer::sendFrame(SOCKET client, const std::string& text) {
    std::vector<uint8_t> frame;
    frame.reserve(text.size() + 10);
    frame.push_back(0x81); // FIN + Text frame

    size_t len = text.size();
    if (len <= 125) {
        frame.push_back(static_cast<uint8_t>(len));
    } else if (len <= 65535) {
        frame.push_back(126);
        frame.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
        frame.push_back(static_cast<uint8_t>(len & 0xFF));
    } else {
        return false;
    }

    frame.insert(frame.end(), text.begin(), text.end());
    int sent = send(client, reinterpret_cast<const char*>(frame.data()), static_cast<int>(frame.size()), 0);
    return sent == static_cast<int>(frame.size());
}

void TelemetryServer::broadcastText(const std::string& message) {
    if (!hasClients()) return;

    std::lock_guard<std::mutex> lock(clientsMutex_);
    for (auto it = clients_.begin(); it != clients_.end();) {
        if (!sendFrame(*it, message)) {
            closesocket(*it);
            it = clients_.erase(it);
        } else {
            ++it;
        }
    }
    clientCount_.store(static_cast<int>(clients_.size()));
}

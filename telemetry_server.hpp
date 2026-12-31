#pragma once

#include <winsock2.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct HttpResponse {
    int statusCode = 200;
    std::string statusText = "OK";
    std::string contentType = "application/json; charset=utf-8";
    std::string body;
};

class TelemetryServer {
public:
    using HttpHandler = std::function<HttpResponse(const std::string& method,
                                                   const std::string& path,
                                                   const std::string& body)>;

    TelemetryServer() = default;
    ~TelemetryServer();

    void setHttpHandler(HttpHandler handler);

    bool start(uint16_t port = 8765);
    void stop();

    bool hasClients() const;
    void broadcastText(const std::string& message);

private:
    std::atomic<bool> running_{false};
    SOCKET listenSocket_ = INVALID_SOCKET;
    std::thread serverThread_;

    mutable std::mutex handlerMutex_;
    HttpHandler httpHandler_;

    mutable std::mutex clientsMutex_;
    std::vector<SOCKET> clients_;
    std::atomic<int> clientCount_{0};

    void acceptLoop();
    void handleConnection(SOCKET client);
    static bool performHandshake(SOCKET client, const std::string& req);
    static void sendHttpResponse(SOCKET client, const HttpResponse& resp);
    static std::string computeWebSocketAccept(const std::string& clientKey);
    static bool sendFrame(SOCKET client, const std::string& text);
};

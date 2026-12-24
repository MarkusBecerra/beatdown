#include "http_server.hpp"
#include <atomic>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using Socket = SOCKET;
static void close_socket(Socket socket) { closesocket(socket); }
#else
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using Socket = int;
static void close_socket(Socket socket) { close(socket); }
#endif

struct HttpServer::State {
    std::function<std::string(const std::string&)> answer;
    Socket listener{};
    int port = 0;
    std::atomic<bool> stop{false};
    std::thread thread;

    // False if nothing arrives for 50 ms, so that `stop` is noticed.
    static bool readable(Socket socket) {
        fd_set sockets;
        FD_ZERO(&sockets);
        FD_SET(socket, &sockets);
        timeval wait{0, 50000};
        return select(static_cast<int>(socket) + 1, &sockets, nullptr, nullptr, &wait) > 0;
    }

    void serve(Socket client) {
        std::string request;
        char buffer[4096];
        while (!stop && request.find("\r\n\r\n") == std::string::npos) {
            if (!readable(client)) continue;
            const auto got = recv(client, buffer, sizeof buffer, 0);
            if (got <= 0) return;
            request.append(buffer, static_cast<size_t>(got));
        }
        const size_t start = request.find(' ') + 1;
        const std::string response = answer(request.substr(start, request.find(' ', start) - start));
        for (size_t sent = 0; sent < response.size();) {
#ifdef MSG_NOSIGNAL
            const auto wrote = send(client, response.data() + sent, static_cast<int>(response.size() - sent), MSG_NOSIGNAL);
#else
            const auto wrote = send(client, response.data() + sent, static_cast<int>(response.size() - sent), 0);
#endif
            if (wrote <= 0) return;
            sent += static_cast<size_t>(wrote);
        }
    }

    void run() {
        while (!stop) {
            if (!readable(listener)) continue;
            const Socket client = accept(listener, nullptr, nullptr);
#ifdef SO_NOSIGPIPE
            int on = 1;
            setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
            serve(client);
            close_socket(client);
        }
    }
};

HttpServer::HttpServer(std::function<std::string(const std::string&)> answer) : state_(new State) {
#ifdef _WIN32
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) throw std::runtime_error("HttpServer: WSAStartup");
#endif
    state_->answer = std::move(answer);
    state_->listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof address;
    if (bind(state_->listener, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0 || listen(state_->listener, 8) != 0 ||
        getsockname(state_->listener, reinterpret_cast<sockaddr*>(&address), &size) != 0)
        throw std::runtime_error("HttpServer: cannot listen");
    state_->port = ntohs(address.sin_port);
    state_->thread = std::thread([state = state_.get()] { state->run(); });
}

HttpServer::~HttpServer() {
    state_->stop = true;
    state_->thread.join();
    close_socket(state_->listener);
#ifdef _WIN32
    WSACleanup();
#endif
}

std::string HttpServer::url(const std::string& path) const { return "http://127.0.0.1:" + std::to_string(state_->port) + path; }

#pragma once
#include <functional>
#include <memory>
#include <string>

// A web server on 127.0.0.1 for tests, on a free port and its own thread, one request at a time.
// `answer` gets the requested path and returns the whole response, headers included, or "" to hang
// up without answering.
class HttpServer {
public:
    explicit HttpServer(std::function<std::string(const std::string& path)> answer);
    ~HttpServer();
    std::string url(const std::string& path) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <csignal>
#include <format>
#include <iostream>
#include <string>

namespace {

httplib::Server* g_server = nullptr;

void handle_signal(int signal) {
    if (signal == SIGINT || signal == SIGTERM) {
        if (g_server != nullptr) {
            g_server->stop();
        }
    }
}

std::string current_iso_utc() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto secs = floor<seconds>(now);
    return std::format("{:%Y-%m-%dT%H:%M:%SZ}", secs);
}

} // namespace

int main() {
    httplib::Server server;
    g_server = &server;

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    std::atomic<uint64_t> received_count{0};

    server.Get("/health", [](const httplib::Request&, httplib::Response& res) {
        nlohmann::json body = {{"status", "ok"}};
        res.set_content(body.dump(), "application/json");
    });

    server.Post("/events", [&received_count](const httplib::Request& req, httplib::Response& res) {
        try {
            auto parsed = nlohmann::json::parse(req.body);
            if (!parsed.contains("source") || !parsed["source"].is_string() ||
                !parsed.contains("payload")) {
                res.status = 400;
                res.set_content(R"({"error":"missing or invalid 'source' or 'payload'"})",
                                "application/json");
                return;
            }

            const uint64_t id = ++received_count;
            nlohmann::json out = {
                {"id", id},
                {"received_at", current_iso_utc()},
                {"source", parsed["source"]},
                {"payload", parsed["payload"]}
            };

            res.status = 201;
            res.set_content(out.dump(), "application/json");
        } catch (const nlohmann::json::parse_error&) {
            res.status = 400;
            res.set_content(R"({"error":"invalid json"})", "application/json");
        }
    });

    const std::string host = "0.0.0.0";
    const int port = 8080;

    std::cout << "Starting event_ingestor on " << host << ":" << port << std::endl;
    if (!server.listen(host, port)) {
        std::cerr << "Failed to start HTTP server" << std::endl;
        return 1;
    }

    std::cout << "event_ingestor stopped cleanly" << std::endl;
    return 0;
}

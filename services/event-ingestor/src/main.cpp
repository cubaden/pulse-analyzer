#include <httplib.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <deque>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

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
    const std::time_t now_c = system_clock::to_time_t(now);
    std::tm utc_tm{};
#if defined(_WIN32)
    gmtime_s(&utc_tm, &now_c);
#else
    gmtime_r(&now_c, &utc_tm);
#endif
    std::ostringstream oss;
    oss << std::put_time(&utc_tm, "%Y-%m-%dT%H:%M:%SZ");
    return oss.str();
}

class EventStore {
public:
    explicit EventStore(std::size_t max_events)
        : max_events_(max_events == 0 ? 1 : max_events) {}

    nlohmann::json add(const std::string& source,
                       const std::string& category,
                       const nlohmann::json& payload,
                       const std::string& received_at) {
        std::scoped_lock lock(mutex_);
        const std::uint64_t id = ++next_id_;

        nlohmann::json ev = {
            {"id", id},
            {"received_at", received_at},
            {"source", source},
            {"category", category},
            {"payload", payload}
        };

        if (events_.size() >= max_events_) {
            events_.pop_front();
        }
        events_.push_back(ev);
        return ev;
    }

    nlohmann::json recent(std::size_t limit) const {
        std::scoped_lock lock(mutex_);
        const std::size_t count = events_.size() < limit ? events_.size() : limit;

        std::vector<nlohmann::json> items;
        items.reserve(count);

        auto it = events_.end();
        for (std::size_t i = 0; i < count; ++i) {
            --it;
            items.push_back(*it);
        }

        return nlohmann::json{
            {"total_stored", events_.size()},
            {"total_ingested", next_id_},
            {"returned", items.size()},
            {"events", items}
        };
    }

private:
    mutable std::mutex mutex_;
    std::deque<nlohmann::json> events_;
    std::size_t max_events_;
    std::uint64_t next_id_ = 0;
};

} // namespace

int main() {
    httplib::Server server;
    g_server = &server;

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    EventStore store(1000);

    server.Get("/health", [](const httplib::Request&, httplib::Response& res) {
        nlohmann::json body = {{"status", "ok"}};
        res.set_content(body.dump(), "application/json");
    });

    server.Post("/events", [&store](const httplib::Request& req, httplib::Response& res) {
        try {
            const auto parsed = nlohmann::json::parse(req.body);
            if (!parsed.contains("source") || !parsed["source"].is_string() ||
                parsed["source"].get<std::string>().empty() ||
                !parsed.contains("payload")) {
                res.status = 400;
                res.set_content(
                    R"({"error":"missing or invalid non-empty 'source' or 'payload'"})",
                    "application/json");
                return;
            }

            std::string category = "general";
            if (parsed.contains("category")) {
                if (!parsed["category"].is_string() ||
                    parsed["category"].get<std::string>().empty()) {
                    res.status = 400;
                    res.set_content(R"({"error":"'category' must be a non-empty string"})",
                                    "application/json");
                    return;
                }
                category = parsed["category"].get<std::string>();
            }

            const auto created = store.add(
                parsed["source"].get<std::string>(),
                category,
                parsed["payload"],
                current_iso_utc());

            res.status = 201;
            res.set_content(created.dump(), "application/json");
        } catch (const nlohmann::json::parse_error&) {
            res.status = 400;
            res.set_content(R"({"error":"invalid json"})", "application/json");
        }
    });

    server.Get("/events", [&store](const httplib::Request& req, httplib::Response& res) {
        std::size_t limit = 50;
        if (req.has_param("limit")) {
            try {
                const int parsed_limit = std::stoi(req.get_param_value("limit"));
                if (parsed_limit <= 0) {
                    res.status = 400;
                    res.set_content(R"({"error":"'limit' must be a positive integer"})",
                                    "application/json");
                    return;
                }
                limit = static_cast<std::size_t>(parsed_limit);
                if (limit > 1000) {
                    limit = 1000;
                }
            } catch (const std::exception&) {
                res.status = 400;
                res.set_content(R"({"error":"invalid 'limit' query parameter"})",
                                "application/json");
                return;
            }
        }

        const auto payload = store.recent(limit);
        res.status = 200;
        res.set_content(payload.dump(), "application/json");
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

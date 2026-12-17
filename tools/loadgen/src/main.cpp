#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Config {
    std::string base_url = "http://localhost:8080";
    int threads = 4;
    int total_requests = 1000;
};

Config parse_args(int argc, char* argv[]) {
    Config cfg;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--url" && i + 1 < argc) {
            cfg.base_url = argv[++i];
        } else if (arg == "--threads" && i + 1 < argc) {
            cfg.threads = std::max(1, std::stoi(argv[++i]));
        } else if (arg == "--requests" && i + 1 < argc) {
            cfg.total_requests = std::max(1, std::stoi(argv[++i]));
        }
    }
    return cfg;
}

double percentile_ms(std::vector<double>& sorted_ms, double p) {
    if (sorted_ms.empty()) {
        return 0.0;
    }
    const std::size_t idx = static_cast<std::size_t>(
        (p / 100.0) * static_cast<double>(sorted_ms.size() - 1));
    return sorted_ms[idx];
}

} // namespace

int main(int argc, char* argv[]) {
    const Config cfg = parse_args(argc, argv);

    std::atomic<int> next_req{0};
    std::atomic<int> ok_count{0};
    std::atomic<int> err_count{0};

    std::mutex latencies_mutex;
    std::vector<double> latencies_ms;
    latencies_ms.reserve(static_cast<std::size_t>(cfg.total_requests));

    const auto start_time = std::chrono::steady_clock::now();

    std::vector<std::thread> workers;
    workers.reserve(static_cast<std::size_t>(cfg.threads));

    for (int t = 0; t < cfg.threads; ++t) {
        workers.emplace_back([&, t]() {
            httplib::Client client(cfg.base_url);
            client.set_connection_timeout(5, 0);
            client.set_read_timeout(5, 0);
            client.set_keep_alive(true);

            while (true) {
                const int req_idx = next_req.fetch_add(1, std::memory_order_relaxed);
                if (req_idx >= cfg.total_requests) {
                    break;
                }

                nlohmann::json body = {
                    {"source", "loadgen"},
                    {"category", "benchmark"},
                    {"payload", {
                        {"worker", t},
                        {"seq", req_idx},
                        {"value", 100.0 + static_cast<double>(req_idx % 50) * 0.25}
                    }}
                };

                const auto req_start = std::chrono::steady_clock::now();
                auto res = client.Post("/events", body.dump(), "application/json");
                const auto req_end = std::chrono::steady_clock::now();

                const double elapsed_ms =
                    std::chrono::duration<double, std::milli>(req_end - req_start).count();

                if (res && res->status == 201) {
                    ok_count.fetch_add(1, std::memory_order_relaxed);
                    std::scoped_lock lock(latencies_mutex);
                    latencies_ms.push_back(elapsed_ms);
                } else {
                    err_count.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }

    for (auto& w : workers) {
        w.join();
    }

    const auto end_time = std::chrono::steady_clock::now();
    const double total_sec =
        std::chrono::duration<double>(end_time - start_time).count();

    std::sort(latencies_ms.begin(), latencies_ms.end());

    const int ok = ok_count.load();
    const int err = err_count.load();
    const double rps = total_sec > 0.0 ? static_cast<double>(ok) / total_sec : 0.0;

    std::cout << "Target: " << cfg.base_url << "\n"
              << "Threads: " << cfg.threads << ", Total requests: " << cfg.total_requests << "\n"
              << "201 OK: " << ok << ", Errors: " << err << "\n"
              << "Duration: " << total_sec << " s\n"
              << "Throughput: " << rps << " req/s\n"
              << "Latency p50: " << percentile_ms(latencies_ms, 50.0) << " ms\n"
              << "Latency p95: " << percentile_ms(latencies_ms, 95.0) << " ms\n"
              << "Latency p99: " << percentile_ms(latencies_ms, 99.0) << " ms\n";

    return err == 0 ? 0 : 1;
}

#pragma once

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace autosalon {

using json = nlohmann::json;

inline void set_error(httplib::Response& response, int status,
                      const std::string& code, const std::string& message) {
    response.status = status;
    response.set_content(
        json{{"error", {{"code", code}, {"message", message}, {"details", json::array()}}}}.dump(),
        "application/json; charset=utf-8");
}

struct AccountContext {
    std::string id;
    std::string role;
    bool authenticated = false;
    bool blocked = false;
};

// Вызывается после загрузки аккаунта из БД. Сам X-User-Id не является
// доказательством личности и не должен приниматься без доверенной проверки.
inline bool require_role(const AccountContext& account,
                         const std::unordered_set<std::string>& allowed,
                         httplib::Response& response) {
    if (!account.authenticated || account.blocked) {
        set_error(response, 401, "UNAUTHORIZED", "Требуется аутентификация");
        return false;
    }
    if (allowed.find(account.role) == allowed.end()) {
        set_error(response, 403, "FORBIDDEN", "Недостаточно прав для выполнения операции");
        return false;
    }
    return true;
}

class RateLimiter {
public:
    explicit RateLimiter(std::size_t max_requests = 60,
                         std::chrono::seconds window = std::chrono::seconds(60))
        : max_requests_(max_requests), window_(window) {}

    bool allow(const std::string& key) {
        const auto now = Clock::now();
        std::lock_guard<std::mutex> lock(mutex_);
        auto& bucket = buckets_[key];
        if (bucket.started.time_since_epoch().count() == 0 ||
            now - bucket.started >= window_) {
            bucket.started = now;
            bucket.count = 0;
        }
        if (bucket.count >= max_requests_) return false;
        ++bucket.count;
        return true;
    }

    void apply(const std::string& key, httplib::Response& response) {
        if (!allow(key)) {
            response.set_header("Retry-After", std::to_string(window_.count()));
            set_error(response, 429, "TOO_MANY_REQUESTS",
                      "Превышен лимит запросов. Повторите попытку позже.");
        }
    }

private:
    using Clock = std::chrono::steady_clock;
    struct Bucket {
        Clock::time_point started{};
        std::size_t count = 0;
    };

    const std::size_t max_requests_;
    const std::chrono::seconds window_;
    std::mutex mutex_;
    std::unordered_map<std::string, Bucket> buckets_;
};

} // namespace autosalon

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <deque>
#include <nlohmann/json.hpp>
#include <utility>

// Simulated ping: the round is the server and the player perceives it late.
namespace av::sim::net {

inline constexpr double max_ping_ms = 150;
inline constexpr double bot_ping_ms = 35;

[[nodiscard]] inline int ping_ticks(double ms)
{
    return ms > 0 ? std::max(1, static_cast<int>(std::lround(ms * 0.128))) : 0;
}

[[nodiscard]] inline double ping_from(const nlohmann::json& rules)
{
    const auto it = rules.find("netPing");
    if (it == rules.end() || !it->is_number()) return 0;
    const double ms = it->get<double>();
    return std::isfinite(ms) ? std::clamp(ms, 0.0, max_ping_ms) : 0;
}

template <class T>
class History {
public:
    explicit History(std::size_t depth = 0) : depth_(depth) {}

    void push(T value)
    {
        values_.push_front(std::move(value));
        if (values_.size() > depth_ + 1) values_.pop_back();
    }

    // The value pushed n pushes before the newest, or the oldest one kept.
    [[nodiscard]] const T& ago(std::size_t n) const
    {
        return values_[std::min(n, values_.size() - 1)];
    }

private:
    std::size_t depth_;
    std::deque<T> values_;
};

}

#pragma once
#include <cmath>
#include <deque>
#include <stdexcept>

namespace fog {

// Backend-independent rolling frame-period meter. Caller measures start-to-start,
// including rendering, conversion/upload, UI, swap/presentation, and pacing.
class FrameMeter {
public:
    void record(double seconds) {
        if (!std::isfinite(seconds) || seconds <= 0) throw std::invalid_argument("Invalid frame period.");
        periods_.push_back(seconds);
        total_ += seconds;
        while (periods_.size() > 1 && total_ - periods_.front() >= 0.5) {
            total_ -= periods_.front();
            periods_.pop_front();
        }
    }
    double fps() const { return periods_.empty() ? 0 : periods_.size()/total_; }
    double frame_ms() const { return periods_.empty() ? 0 : 1000*total_/periods_.size(); }
private:
    std::deque<double> periods_;
    double total_ = 0;
};
} // namespace fog

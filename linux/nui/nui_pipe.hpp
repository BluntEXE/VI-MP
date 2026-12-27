// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cerrno>
#include <deque>
#include <string>
#include <unistd.h>

#include "nui_core.hpp"

namespace vimp_nui {
// Retain the unwritten tail rather than re-sending it or copying megabytes forward
// on each short write. A full queue is an explicit terminal error, never a dropped frame.
class PipeQueue {
    std::deque<std::string> frames_;
    size_t bytes_ = 0, off_ = 0;
public:
    bool empty() const { return frames_.empty(); }
    bool push(std::string frame, size_t limit = 2u * kMaxFrameBytes) {
        if (frame.empty() || bytes_ > limit || frame.size() > limit - bytes_) return false;
        bytes_ += frame.size();
        frames_.push_back(std::move(frame));
        return true;
    }
    bool drain(int fd) {
        while (!frames_.empty()) {
            const auto &f = frames_.front();
            const ssize_t n = ::write(fd, f.data() + off_, f.size() - off_);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return true;
            if (n <= 0) return false;
            off_ += static_cast<size_t>(n);
            bytes_ -= static_cast<size_t>(n);
            if (off_ == f.size()) { frames_.pop_front(); off_ = 0; }
        }
        return true;
    }
    void clear() { frames_.clear(); off_ = bytes_ = 0; }
};
} // namespace vimp_nui

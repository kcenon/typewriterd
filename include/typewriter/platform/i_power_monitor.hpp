#pragma once

#include <functional>

namespace typewriter {

class IPowerMonitor {
public:
    using Callback = std::function<void()>;

    virtual ~IPowerMonitor() = default;

    virtual void start(Callback on_will_sleep, Callback on_did_wake) = 0;
    virtual void stop() = 0;
};

}  // namespace typewriter

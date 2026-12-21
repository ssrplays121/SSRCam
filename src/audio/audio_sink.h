#pragma once
#include <memory>
#include <string>
#include <vector>

#include "audio/ring_buffer.h"

namespace ssrcam {

struct AudioEndpointInfo {
    std::string id;
    std::string name;
    bool is_virtual = false;
};

// Drains a RingBufferI16 into a virtual microphone endpoint on its own
// real-time output thread. The decode thread only ever calls Write() on
// the ring buffer; it never touches the platform audio API directly.
class AudioSink {
public:
    virtual ~AudioSink() = default;
    virtual void SetPreferredEndpointId(const std::string& /*endpoint_id*/) {}
    virtual bool Start(RingBufferI16& source, std::string* error) = 0;
    virtual void Stop() = 0;
    virtual std::string EndpointName() const { return {}; }
    virtual bool IsHealthy() const { return true; }
    virtual std::string LastError() const { return {}; }

    static std::vector<AudioEndpointInfo> EnumerateOutputEndpoints();
    static std::unique_ptr<AudioSink> Create();
};

} // namespace ssrcam

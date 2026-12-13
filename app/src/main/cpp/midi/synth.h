#pragma once
#include "bank.h"
#include "vendor/tsf.h"
#include <memory>
#include <vector>

namespace winlite::midi {
class Synth {
    std::unique_ptr<tsf,decltype(&tsf_close)> bank{nullptr,tsf_close};
    std::vector<uint8_t> message;
    float volume=1.0f;
    bool prepared=false;
    bool opened=false;
    void reset();
    void sysex(Bytes data);
public:
    explicit Synth(Bytes data);
    bool active() const { return opened; }
    void configure(int rate);
    void receive(Bytes packet);
    void render(float* samples,int frames);
};
}

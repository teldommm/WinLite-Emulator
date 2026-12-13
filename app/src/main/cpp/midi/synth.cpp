#include <cstddef>
#define TSF_IMPLEMENTATION
#define TSF_NO_STDIO
#include "synth.h"
#include <algorithm>

namespace winlite::midi {
Synth::Synth(Bytes data) {
    validate(data);
    bank.reset(tsf_load_memory(data.data(),int(data.size())));
    ensure(bank && tsf_get_presetcount(bank.get())>0);
    if (!tsf_set_max_voices(bank.get(),128)) throw std::bad_alloc();
    configure(48000);
}

void Synth::configure(int rate) {
    tsf_set_output(bank.get(),TSF_STEREO_INTERLEAVED,rate,-6.0f);
}

void Synth::reset() {
    message.clear();
    auto f=bank.get();
    tsf_reset(f);
    volume=1.0f;
    for (int c=0;c<16;c++) {
        if (!tsf_channel_set_presetindex(f,c,0)) throw std::bad_alloc();
        tsf_channel_set_presetnumber(f,c,0,c==9);
    }
}

void Synth::sysex(Bytes data) {
    if (data.empty()) return;
    if (data.front()==0xf0) message.clear();
    else if (message.empty()) return;
    if (data.size()>65536-message.size()) { message.clear(); return; }
    message.insert(message.end(),data.begin(),data.end());
    if (message.back()!=0xf7) {
        if (!prepared) message.clear();
        return;
    }
    if (message.size()>=3 && std::all_of(message.begin()+1,message.end()-1,[](uint8_t v){return v<128;})) {
        auto& m=message;
        if (m.size()==6 && m[1]==0x7e && m[3]==9 && (m[4]==1 || m[4]==3)) reset();
        else if (m.size()==8 && m[1]==0x7f && m[3]==4 && m[4]==1)
            volume=(m[5]+128*m[6])/16383.0f;
    }
    message.clear();
}

void Synth::receive(Bytes p) {
    if (p.empty()) return;
    enum Request { Short=1, Long, Prepare, Unprepare, Open, Close, Reset };
    if (p[0]==Open) {
        if (!opened) { reset(); opened=true; }
        return;
    }
    if (!opened) return;
    switch (p[0]) {
        case Close:
            opened=prepared=false;
            message.clear();
            tsf_reset(bank.get());
            return;
        case Reset: reset(); return;
        case Prepare: message.clear(); message.reserve(65536); prepared=true; return;
        case Unprepare: prepared=false; std::vector<uint8_t>().swap(message); return;
        case Long: sysex(p.subspan(1)); return;
        case Short: break;
        default: return;
    }
    if (p.size()<3 || p.size()>9 || p[1]<128 || p[1]>=240 || p[2]>=128) return;
    int op=p[1]>>4, channel=p[1]&15, key=p[2];
    if (op!=12 && op!=13 && (p.size()<4 || p[3]>=128)) return;
    auto f=bank.get();
    switch (op) {
        case 8: tsf_channel_note_off(f,channel,key); break;
        case 9:
            if (p[3]) tsf_channel_note_on(f,channel,key,p[3]/127.0f);
            else tsf_channel_note_off(f,channel,key);
            break;
        case 11: tsf_channel_midi_control(f,channel,key,p[3]); break;
        case 12: tsf_channel_set_presetnumber(f,channel,key,channel==9); break;
        case 14: tsf_channel_set_pitchwheel(f,channel,key+128*p[3]); break;
    }
}

void Synth::render(float* samples,int frames) {
    if (!opened) std::fill_n(samples,2*frames,0.0f);
    else {
        tsf_render_float(bank.get(),samples,frames,0);
        for (int i=0;i<frames*2;i++) samples[i]=std::clamp(samples[i]*volume,-1.0f,1.0f);
    }
}
}

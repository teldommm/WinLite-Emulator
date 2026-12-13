#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace winlite::input {
// UI-thread owned. The list for each finger stays sorted in layout order,
// including overlaps. A move visits only captured controls unless a swipe exits.
class TouchRouter {
    struct Element {
        float left,top,right,bottom,zone;
        bool swipe;
        int owner,next;
        bool contains(float x,float y) const {
            auto px=std::trunc(x+.5f),py=std::trunc(y+.5f);
            return px>=left && px<right && py>=top && py<bottom;
        }
        bool dynamic(float x,float y,float width,float height) const {
            float half=(right-left)*.5f*zone;
            float cx=std::floor((left+right)*.5f),cy=std::floor((top+bottom)*.5f);
            return zone>0 && x>=0 && y>=0 && x<width && y<height &&
                   x>=cx-half && x<cx+half && y>=cy-half && y<cy+half;
        }
    };
    std::vector<Element> elements;
    std::array<int,32> head;
    void rebuild() {
        head.fill(-1);
        for (int i=int(elements.size())-1;i>=0;--i) {
            auto& item=elements[i];
            if (item.owner<0) continue;
            item.next=head[item.owner];
            head[item.owner]=i;
        }
    }
public:
    static constexpr int Fields=7, Down=0, Move=1, Up=2;
    std::vector<int> result;
    TouchRouter() { head.fill(-1); }
    int size() const { return int(elements.size()); }

    void layout(const float* data,int n) {
        result.reserve(1+n+3*32);
        elements.resize(n);
        for (int i=0;i<n;++i,data+=Fields) {
            int owner=data[6]>=0 && data[6]<32 ? int(data[6]) : -1;
            elements[i]={data[0],data[1],data[2],data[3],data[4],data[5]!=0,owner,-1};
        }
        rebuild();
    }

    // Capture mask, then one record per input pointer: release index, press index, count, indices.
    // On down the press index identifies a second-pass dynamic stick.
    void route(int action,const float* pointers,int count,float width,float height) {
        result.clear();
        result.push_back(0);
        for (int p=0;p<count;++p,pointers+=3) {
            int id=int(pointers[0]);
            float x=pointers[1],y=pointers[2];
            int release=-1,press=-1;
            if (action==Down) {
                bool hit=false;
                for (auto& item:elements) {
                    if (item.owner<0 && item.contains(x,y)) {
                        item.owner=id;
                        hit=true;
                    }
                }
                if (!hit) for (int i=0;i<size();++i) {
                    auto& item=elements[i];
                    if (item.owner<0 && item.dynamic(x,y,width,height)) {
                        item.owner=id;
                        press=i;
                        break;
                    }
                }
                rebuild();
            } else if (action==Move && head[id]>=0) {
                auto& source=elements[head[id]];
                if (source.swipe && !source.contains(x,y)) {
                    for (int i=0;i<size();++i) {
                        auto& target=elements[i];
                        if (!target.swipe || target.owner>=0 || !target.contains(x,y)) continue;
                        release=head[id];
                        source.owner=-1;
                        press=i;
                        target.owner=id;
                        rebuild();
                        break;
                    }
                }
            }
            result.push_back(release);
            result.push_back(press);
            auto offset=result.size();
            result.push_back(0);
            for (int i=head[id];i>=0;i=elements[i].next) {
                result.push_back(i);
                ++result[offset];
                if (action==Up) elements[i].owner=-1;
            }
            if (action==Up) head[id]=-1;
        }
        uint32_t mask=0;
        for (unsigned id=0;id<head.size();++id) if (head[id]>=0) mask|=1u<<id;
        result[0]=int(mask);
    }
};
}

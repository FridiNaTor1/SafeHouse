#pragma once

// A Sly 3 prop's native break sequence. Addresses below are relative to its
// Objects.bin part and come from EDITRECORDER, never from a pattern search.
#include <cstdint>
#include <cstring>
#include <vector>

namespace edimpl::prop
{
using Bytes = std::vector<uint8_t>;
struct Field
{
    int id;
    std::size_t start, end;
};

inline int32_t number(const uint8_t* src)
{
    int32_t result;
    std::memcpy(&result, src, sizeof(result));
    return result;
}

inline Bytes command(int id, int kind, int value)
{
    Bytes result{uint8_t(id), uint8_t(id>>8), uint8_t(kind), 0, 0, 0, 0, 0};
    std::memcpy(result.data()+4,&value,4);
    return result;
}

// An empty first event absorbs N-1 hits before the original event runs.
// Putting the hit count on the original event would still remove the prop
// on the first hit. Non-positive counts repeat the empty event indefinitely.
// Remember the prior threshold in its magnitude so the toggle is reversible.
inline Bytes delay(bool enabled, int hits)
{
    if (enabled && hits==1) return {};
    Bytes result=command(1128,6,-1);
    const auto threshold=command(1130,5,enabled ? hits-1 : -hits);
    result.insert(result.end(),threshold.begin(),threshold.end());
    return result;
}

struct Rule
{
    static constexpr int none=-2, automatic=-1, maxHits=20, maxCoins=50;
    int hits=1, coins=none;
    bool enabled=true;
    std::size_t start=0, action=0, loot=0;

    // Accept a single unconditional remove-self event. Scripted switches,
    // task progress, shared events and other event chains need their own UI.
    bool read(const Bytes& data, const std::vector<Field>& fields, std::size_t end)
    {
        *this=Rule{};
        if (fields.empty() || end>data.size() || data.size()-end<2 || data[end]!=255 || data[end+1]!=255)
            return false;
        std::size_t next=fields.front().start;
        for (const auto& f:fields)
        {
            if (f.start!=next || f.end> end || f.end<f.start || f.end-f.start<2 ||
                (data[f.start] | (int(data[f.start+1])<<8))!=f.id) return false;
            next=f.end;
        }
        if (next!=end) return false;
        auto typed=[&](const Field& f, int kind) {
            return f.end-f.start==8 && data[f.start+2]==kind && !data[f.start+3];
        };
        auto arg=[&](const Field& f) { return number(data.data()+f.start+4); };
        auto event=[&](const Field& f) { return f.id==1128 && typed(f,6) && arg(f)==-1; };
        std::size_t i=0;
        for (;i<fields.size() && fields[i].id!=1128;++i)
            if (fields[i].id>=1126 && fields[i].id<=1146) return false;
        if (i==fields.size() || !event(fields[i])) return false;
        start=fields[i].start;
        if (i+2<fields.size() && fields[i+1].id==1130 && event(fields[i+2]))
        {
            const auto& count=fields[i+1];
            if (!typed(count,5)) return false;
            const int n=arg(count);
            if (!n || n < -maxHits || n>=maxHits) return false;
            enabled=n>0;
            hits=enabled ? n+1 : -n;
            i+=2;
        }
        action=fields[i++].start;
        loot=end;
        bool remove=false;
        if (fields.size()-i>=64) return false;
        for (;i<fields.size();++i)
        {
            const Field& f=fields[i];
            switch(f.id)
            {
            case 1131: case 1132: case 1133: case 1134: break; // origin, effect, camera, rumble
            case 1140:
                if (remove || !typed(f,6) || arg(f)!=-1) return false;
                remove=true;
                break;
            case 1135:
                if (coins!=none || !typed(f,5)) return false;
                loot=f.start;
                coins=arg(f);
                if (coins<automatic || coins>maxCoins) return false;
                break;
            default: return false;
            }
        }
        return remove;
    }
};
} // namespace edimpl::prop

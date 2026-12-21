#pragma once
#include <windows.h>
#include <cstring>

namespace DisplayPower {
// GUID_CONSOLE_DISPLAY_STATE. The SDK's extern GUID needs an extra import library.
inline constexpr GUID setting{0x6fe69556,0x704a,0x47a0,{0x8f,0x24,0xc2,0x8d,0x93,0x6f,0xda,0x47}};
enum class Event { Ignore, On, Dim, Stop };

inline Event classify(WPARAM type, LPARAM parameter) {
    if(type==PBT_APMSUSPEND)return Event::Stop;
    if(type!=PBT_POWERSETTINGCHANGE || !parameter)return Event::Ignore;
    const auto *change=reinterpret_cast<const POWERBROADCAST_SETTING*>(parameter);
    if(!IsEqualGUID(change->PowerSetting,setting) || change->DataLength!=sizeof(DWORD))
        return Event::Ignore;
    DWORD value;
    std::memcpy(&value,change->Data,sizeof(value));
    switch(value){
    case 0: return Event::Stop;
    case 1: return Event::On;
    case 2: return Event::Dim;
    default: return Event::Ignore;
    }
}
}

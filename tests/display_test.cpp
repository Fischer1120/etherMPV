#include "DisplayPower.h"

int main(){
    using namespace DisplayPower;
    struct Packet { POWERBROADCAST_SETTING change; BYTE padding[sizeof(DWORD)]; } packet{};
    packet.change.PowerSetting=setting;
    packet.change.DataLength=sizeof(DWORD);
    auto send=[&](DWORD value){
        std::memcpy(packet.change.Data,&value,sizeof(value));
        return classify(PBT_POWERSETTINGCHANGE,reinterpret_cast<LPARAM>(&packet.change));
    };
    if(send(1)!=Event::On || send(2)!=Event::Dim || send(0)!=Event::Stop)return 1;
    if(send(42)!=Event::Ignore || classify(PBT_APMSUSPEND,0)!=Event::Stop)return 2;
    packet.change.DataLength=1;
    if(send(0)!=Event::Ignore || classify(PBT_POWERSETTINGCHANGE,0)!=Event::Ignore)return 3;
    packet.change.DataLength=sizeof(DWORD);
    packet.change.PowerSetting={};
    return send(0)!=Event::Ignore;
}

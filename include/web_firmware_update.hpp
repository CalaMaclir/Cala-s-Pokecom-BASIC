#pragma once
#include "web_update_core.hpp"
#include "verified_firmware.hpp"
namespace rmb::web_update {
using DownloadService=bool (*)(Channel,int,const char*,std::unique_ptr<firmware_update::VerifiedFirmware>&);
inline DownloadService service=nullptr;
inline bool download(Channel channel,int timezone,const char* ntp,std::unique_ptr<firmware_update::VerifiedFirmware>& result) {
    return service && service(channel,timezone,ntp,result);
}
void bind();
}

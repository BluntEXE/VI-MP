// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the C++ entry itself, with a short host header right against a guard page.
// No game, loaded module, real host or installation required.
#include "pengvin_mod.h"
#include "vhshim.h"
#include <windows.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#include <string>
extern "C" bool vimp_start(const void*, void*);
void relayNetConfigure(const pengvin_programs_api_t&,const std::string&,const std::string&) { std::abort(); }
void nuiLinuxConfigure(const pengvin_programs_api_t&,const std::string&) { std::abort(); }
namespace voice { void voiceLinuxConfigure(const pengvin_audio_api_t&,bool){std::abort();} void stopDevices(){std::abort();} }
int DllMain(void*,uint32_t,void*){ std::abort(); }
extern "C" {
void vimp_stream_start(const pengvin_host_api_t*){ std::abort(); }
const char* vhshim_data_dir(){ std::abort(); }
bool vhshim_start(const void*,void*,uint32_t,void*,int(*)(void*),void(*)(void*)){ std::abort(); }
}
void pv_key_event(int,bool){ std::abort(); }
void pv_mouse_buttons(uint8_t){ std::abort(); }
void pv_input_configure(const PvInput*){ std::abort(); }
int main(){
    size_t n = sysconf(_SC_PAGESIZE);
    char* map = static_cast<char*>(mmap(nullptr,n*2,PROT_READ|PROT_WRITE,MAP_ANONYMOUS|MAP_PRIVATE,-1,0));
    if(map==MAP_FAILED || mprotect(map+n,n,PROT_NONE)!=0) return 2;
    uint32_t header[2]{PENGVIN_MOD_ABI_VERSION,8};
    std::memcpy(map+n-8,header,sizeof header);
    pengvin_mod_callbacks_t cb{}; cb.size=sizeof cb;
    pengvin_host_api_t h{}; h.size=sizeof h; h.abi_version=PENGVIN_MOD_ABI_VERSION;
    bool ok = !vimp_start(map+n-8,&cb) && !vimp_start(&h,map+n-4) && !vimp_start(nullptr,&cb) && !vimp_start(&h,nullptr);
    h.abi_version++;
    ok = ok && !vimp_start(&h,&cb);
    munmap(map,2*n);
    return !ok;
}

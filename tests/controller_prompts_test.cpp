#include "generated/default/outrun_init.h"
#include "controller_prompts.h"
#include "menu_pointer.h"
#include <windows.h>
#include <vector>
#include <cstring>
#include <iostream>
#include <stdexcept>
struct Event {uint32_t id,recursive,stack;bool show;};
std::vector<Event> events;
extern "C" REX_FUNC(__imp__sub_822400A8) {
  events.push_back({ctx.r4.u32,ctx.r5.u32,ctx.r1.u32,true});ctx.r3.u32=1;
}
extern "C" REX_FUNC(__imp__sub_82240118) {
  events.push_back({ctx.r4.u32,ctx.r5.u32,ctx.r1.u32,false});ctx.r3.u32=1;
}
void Check(bool ok){if(!ok)throw std::runtime_error("controller prompt isolation failed");}
int main(){try{
 auto* base=static_cast<uint8_t*>(VirtualAlloc(nullptr,65536,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
 Check(base!=nullptr);PPCContext ctx{};ctx.r1.u32=32768;
 auto show=[&](uint32_t id){ctx.r3.u32=123;ctx.r4.u32=id;ctx.r5.u32=1;sub_822400A8(ctx,base);Check(ctx.r3.u32==1);};
 using outrun::pointer::controllerConnected;
 using outrun::pointer::footerWidgets;
 // The footer's icons stay without a controller: the renderer draws keyboard keys into them.
 controllerConnected=false;footerWidgets=0;
 show(0xC50AFA73);Check(events.back().show && footerWidgets==2); // A icon: the Select prompt can be clicked.
 show(0x8984B30A);Check(events.back().show && footerWidgets==2); // Select label.
 show(0x9868EE0B);Check(events.back().show && footerWidgets==3); // B icon: Back.
 ctx.r4.u32=0x9868EE0B;sub_82240118(ctx,base); // The game hides B: hidden, and not clickable.
 Check(!events.back().show && footerWidgets==2);
 // A controller plugged in or pulled out, or the car page: nothing shown or hidden behind the game's back, no register touched.
 auto before=ctx;events.clear();
 for(bool connected:{true,false}){controllerConnected=connected;outrun::prompts::Refresh(ctx,base);}
 outrun::pointer::carFooterUntil=GetTickCount64()+1000;outrun::prompts::Refresh(ctx,base);
 outrun::pointer::carFooterUntil=0;outrun::prompts::Refresh(ctx,base);
 Check(events.empty() && std::memcmp(&before,&ctx,sizeof(ctx))==0);
 show(0xDECBA934);Check(events.back().show && footerWidgets==2); // Car-page arrow untouched.
 VirtualFree(base,0,MEM_RELEASE);
 std::cout<<"PASS: footer prompts stay without a controller, follow the game, and plugging one in changes nothing\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

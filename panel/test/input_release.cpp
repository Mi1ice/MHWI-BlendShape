#include "../InputPolicy.hpp"
#include <cassert>
#include <cstdio>

using namespace morphgui;

int main() {
    KeyRelease release;
    constexpr uint64_t start=0xfffffff0ull;
    release.Begin(start,[](UINT vk){return vk==VK_F13 || vk=='W' || vk==VK_LBUTTON;});
    assert(!release.Block(VK_LBUTTON,true,start));
    assert(release.Block('W',true,start));
    assert(!release.Block('W',false,start+1));
    for (uint64_t t=start+2;t<start+500;t++) {
        assert(release.Block(VK_F13,true,t));
        assert(!release.Block('W',true,t));
        assert(!release.Block('A',true,t));
        assert(!release.Block(VK_ESCAPE,true,t));
    }
    assert(!release.Block(VK_F13,true,start+500));
    assert(!release.Active(start+500));
    std::puts("PASS individual release, stuck key, 500 ms deadline across 32-bit tick wrap");

    release.Begin(start,[](UINT vk){return vk==VK_CAPITAL;});
    BYTE state[256]{};
    state[VK_CAPITAL]=0x81;
    state['W']=0x80;
    assert(release.FilterState(state,start,[](UINT vk){return vk;}));
    assert(state[VK_CAPITAL]==1 && state['W']==0x80);
    assert(!release.FilterState(state,start+1,[](UINT vk){return vk;}));
    assert(!release.Active(start+1));
    assert(MessageKeyCode(VK_CONTROL,(0x1dll<<16)|(1ll<<24),false)==VK_RCONTROL);
    assert(MessageKeyCode('x',1ll<<16,true)==VK_ESCAPE);
    release.Begin(start,[](UINT vk){return vk==VK_CONTROL || vk==VK_RCONTROL;});
    assert(release.Block(VK_CONTROL,true,start));
    assert(!release.Block(VK_LCONTROL,true,start));
    assert(!release.Block(VK_RCONTROL,false,start));
    assert(!release.Active(start));
    std::puts("PASS Win32 state, toggle bits, character scan codes and modifier release");

    release.Begin(start,[](UINT vk){return vk==VK_RETURN;});
    BYTE keyboard[256]{};
    keyboard[0x9c]=0x80;
    keyboard[1]=0x80;
    assert(release.FilterState(keyboard,start,ScanKey));
    assert(keyboard[0x9c]==0 && keyboard[1]==0x80);
    assert(release.Block(VK_RETURN,true,start));
    for (DWORD stride:{16u,24u}) {
        release.Begin(start,[](UINT vk){return vk==VK_ESCAPE;});
        for (bool peek:{true,false}) {
            DWORD records[24]{};
            const auto n=stride/sizeof(DWORD);
            records[0]=1; records[1]=0x80;
            records[n]=0x1c; records[n+1]=0x80; records[2*n-1]=1234;
            records[2*n]=1; records[2*n+1]=0;
            records[3*n]=1; records[3*n+1]=0x80;
            assert(release.FilterData(records,stride,4,start,peek)==3);
            assert(records[0]==0x1c && records[n-1]==1234);
            assert(records[n]==1 && !records[n+1]);
            assert(records[2*n]==1 && records[2*n+1]==0x80);
            assert(release.Active(start)==peek);
        }
    }
    std::puts("PASS DirectInput shared VK, buffered release/repress, DX3 and current strides, peek");

    assert(LostInputFocus(WM_KILLFOCUS,0) && LostInputFocus(WM_ACTIVATEAPP,FALSE));
    assert(LostInputFocus(WM_ACTIVATE,WA_INACTIVE) && LostInputFocus(WM_SIZE,SIZE_MINIMIZED));
    assert(!LostInputFocus(WM_ACTIVATEAPP,TRUE) && !LostInputFocus(WM_ACTIVATE,WA_ACTIVE));
    release.Begin(start,[](UINT vk){return vk==VK_ESCAPE;});
    release.Clear();
    assert(!release.Block(VK_ESCAPE,true,start+1));
    release.Begin(start+2,[](UINT vk){return vk==VK_LBUTTON;});
    assert(!release.Active(start+2));
    std::puts("PASS focus loss detection, cleanup and mouse-only close");
}

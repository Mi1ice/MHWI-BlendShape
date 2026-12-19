#pragma once
#include <Windows.h>
#include <mutex>
#include <utility>
#include <optional>
#include <atomic>
#include <cstdint>
#include <array>
#include <bitset>
#include <cstring>

namespace morphgui {
inline bool ToggleKey(UINT key,bool repeated,bool textInput,unsigned modifiers){return key==VK_DELETE&&!repeated&&!textInput&&modifiers==0;}
// Keep the panel's real cursor visible, but let host show/hide-until-done loops finish.
inline int SuppressedCursorCount(BOOL shown){return shown?0:-1;}
inline bool ImeMessage(UINT message){
    return (message>=WM_IME_STARTCOMPOSITION&&message<=WM_IME_COMPOSITION)||(message>=WM_IME_SETCONTEXT&&message<=WM_IME_KEYUP);
}
inline bool PanelMouseNotice(UINT message){return message==WM_MOUSELEAVE||message==WM_NCMOUSELEAVE||message==WM_CAPTURECHANGED;}
inline constexpr std::array<int,5> MouseVirtualKeys={VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2};
inline bool MouseKey(UINT key) {
    return key==VK_LBUTTON || key==VK_RBUTTON || key==VK_MBUTTON || key==VK_XBUTTON1 || key==VK_XBUTTON2;
}
// DirectInput keyboard offsets use the high bit for extended scan codes.
inline UINT ScanKey(UINT scan) {
    if (!scan || scan>255) return 0;
    if (scan==0xc5) return VK_PAUSE;
    if (scan==0x45) return VK_NUMLOCK;
    return MapVirtualKeyW((scan&0x7f) | ((scan&0x80)?0xe000u:0u),MAPVK_VSC_TO_VK_EX);
}
inline UINT MessageKeyCode(UINT key,LPARAM flags,bool character) {
    if (!character && key!=VK_CONTROL && key!=VK_MENU && key!=VK_SHIFT) return key;
    const auto scan=static_cast<UINT>((flags>>16)&0x7f) | ((flags&(1ll<<24))?0x80u:0u);
    const auto mapped=ScanKey(scan);
    return mapped || character ? mapped : key;
}
inline bool LostInputFocus(UINT msg,WPARAM value) {
    return msg==WM_KILLFOCUS || (msg==WM_ACTIVATE && LOWORD(value)==WA_INACTIVE) ||
           (msg==WM_ACTIVATEAPP && !value) || (msg==WM_SIZE && value==SIZE_MINIMIZED) || msg==WM_NCDESTROY;
}
// Snapshot only the keys down at close. Polls can retire a key, never add one
// or extend its deadline. The hot path needs no lock after the handoff.
class KeyRelease {
    std::atomic_uint64_t until{0};
    std::mutex mutex;
    using Keys=std::bitset<256>;
    Keys held;
    static bool Filter(Keys& keys,UINT key,bool down) {
        if (!key || key>=255 || !keys[key]) return false;
        if (down) return true;
        keys.reset(key);
        // Windows exposes both generic and left/right modifier virtual keys.
        if (key>=VK_LSHIFT && key<=VK_RMENU) {
            if (!keys[key^1u]) keys.reset(VK_SHIFT+(key-VK_LSHIFT)/2);
        } else if (key>=VK_SHIFT && key<=VK_MENU) {
            const UINT left=VK_LSHIFT+2*(key-VK_SHIFT);
            keys.reset(left);
            keys.reset(left+1);
        }
        return false;
    }
public:
    static constexpr uint64_t timeoutMs=500;
    template<class Down> void Begin(uint64_t now,Down down) {
        Keys keys;
        for (UINT key=1;key<255;key++) if (!MouseKey(key) && down(key)) keys.set(key);
        std::scoped_lock lock(mutex);
        held=keys;
        until=held.any()?now+timeoutMs:0;
    }
    void Clear() {
        std::scoped_lock lock(mutex);
        held.reset();
        until=0;
    }
    bool Active(uint64_t now) const { return now<until.load(); }
    bool Block(UINT key,bool down,uint64_t now) {
        if (!key || key>=255 || !Active(now)) return false;
        std::scoped_lock lock(mutex);
        if (!Active(now)) return false;
        if (Filter(held,key,down)) return true;
        if (held.none()) until=0;
        return false;
    }
    template<class ToKey> bool FilterState(BYTE* data,uint64_t now,ToKey toKey) {
        if (!Active(now)) return false;
        // Multiple scan codes (e.g. main and keypad Enter) can share a VK.
        Keys observed,pressed;
        std::array<UINT,256> mapped{};
        for (UINT i=1;i<256;i++) {
            const UINT key=toKey(i);
            if (!key || key>=255) continue;
            mapped[i]=key;
            observed.set(key);
            if (data[i]&0x80) pressed.set(key);
        }
        std::scoped_lock lock(mutex);
        if (!Active(now)) return false;
        const auto released=held & observed & ~pressed;
        for (UINT key=1;key<255;key++) if (released[key]) Filter(held,key,false);
        if (held.none()) until=0;
        bool changed=false;
        for (UINT i=1;i<256;i++) {
            if ((data[i]&0x80) && held[mapped[i]]) {
                data[i]&=0x7f;
                changed=true;
            }
        }
        return changed;
    }
    // DirectInput supports both DX3 and current record sizes. Keep the full
    // stride and order of all unrelated events, including application data.
    DWORD FilterData(void* events,DWORD stride,DWORD count,uint64_t now,bool peek) {
        if (!events || stride<2*sizeof(DWORD) || !Active(now)) return count;
        auto* data=static_cast<BYTE*>(events);
        std::scoped_lock lock(mutex);
        if (!Active(now)) return count;
        auto pending=held;
        DWORD kept=0;
        for (DWORD i=0;i<count;i++) {
            auto* src=data+size_t(i)*stride;
            DWORD fields[2]{};
            std::memcpy(fields,src,sizeof(fields));
            const bool down=(fields[1]&0x80)!=0;
            if (Filter(pending,ScanKey(fields[0]),down)) continue;
            if (i!=kept) std::memmove(data+size_t(kept)*stride,src,stride);
            ++kept;
        }
        if (!peek) {
            held=pending;
            if (held.none()) until=0;
        }
        return kept;
    }
};
struct MouseButtonMessage {int button=-1;bool down=false;};
inline MouseButtonMessage MouseButton(UINT message,WPARAM value){
    switch(message){
    case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK:return {0,true};case WM_LBUTTONUP:return {0,false};
    case WM_RBUTTONDOWN:case WM_RBUTTONDBLCLK:return {1,true};case WM_RBUTTONUP:return {1,false};
    case WM_MBUTTONDOWN:case WM_MBUTTONDBLCLK:return {2,true};case WM_MBUTTONUP:return {2,false};
    case WM_XBUTTONDOWN:case WM_XBUTTONDBLCLK:case WM_XBUTTONUP:
        if(HIWORD(value)==XBUTTON1||HIWORD(value)==XBUTTON2)return {HIWORD(value)==XBUTTON1?3:4,message!=WM_XBUTTONUP};
    }return {};
}
// Preserve native click sequences queued between frames; repair only idle channels.
inline unsigned MouseRepairs(unsigned physical,unsigned rendered,unsigned queued){return (physical^rendered)&~queued&31u;}
inline unsigned LogicalMouse(unsigned physical,bool swapped){return swapped?(physical&~3u)|((physical&1u)<<1)|((physical&2u)>>1):physical;}
inline bool SupersededMouse(uint32_t messageTick,uint32_t repairedTick){return repairedTick!=0&&static_cast<int32_t>(messageTick-repairedTick)<0;}
// Unclip only after NewFrame has consumed the release, including trickled events.
class MouseReleaseHandoff {
    std::mutex mutex;uint64_t generation=0;bool held=false,pending=false,posted=false;
public:
    void Begin(){std::scoped_lock lock(mutex);++generation;held=true;pending=posted=false;}
    void End(){std::scoped_lock lock(mutex);if(held){held=false;pending=true;posted=false;}}
    bool Waiting(){std::scoped_lock lock(mutex);return pending;}
    std::optional<uint64_t> Ready(bool down,bool queuedButtons){std::scoped_lock lock(mutex);if(!pending||posted||down||queuedButtons)return {};posted=true;return generation;}
    bool Complete(uint64_t token,bool physicalDown){std::scoped_lock lock(mutex);if(token!=generation||!pending||!posted)return false;posted=false;if(physicalDown)return false;pending=false;return true;}
    void PostFailed(uint64_t token){std::scoped_lock lock(mutex);if(token==generation)posted=false;}
    void Cancel(){std::scoped_lock lock(mutex);++generation;held=pending=posted=false;}
};
enum class InputPhase:uint16_t {Idle,Entry,Platform,Hotkey,Visibility,Drag,GuiWait,Backend,Route,Host};
struct InputTrace {
    std::atomic_uint64_t active=0,longest=0;
    static uint64_t Pack(UINT message,InputPhase phase,uint32_t tick){return uint64_t(tick)<<32|uint64_t(phase)<<16|(message&0xffff);}
    struct Scope {
        InputTrace& trace;UINT message;uint32_t start=static_cast<uint32_t>(GetTickCount64());uint64_t previous;
        Scope(InputTrace& value,UINT msg):trace(value),message(msg),previous(trace.active.exchange(Pack(msg,InputPhase::Entry,start))){}
        void Phase(InputPhase phase){trace.active=Pack(message,phase,static_cast<uint32_t>(GetTickCount64()));}
        ~Scope(){const auto elapsed=uint64_t(static_cast<uint32_t>(GetTickCount64())-start);auto old=trace.longest.load();while(old<elapsed&&!trace.longest.compare_exchange_weak(old,elapsed)){}trace.active=previous;}
    };
};
struct PlatformUpdate {bool text=false;LONG x=0,y=0;int cursor=0;bool operator==(const PlatformUpdate&)const=default;};
// Render only publishes values. IMM and native cursor calls run on the HWND thread.
class PlatformMailbox {
    std::mutex mutex;PlatformUpdate latest;bool queued=false;
public:
    bool Ime(bool text,LONG x,LONG y){std::scoped_lock lock(mutex);if(latest.text==text&&latest.x==x&&latest.y==y)return false;latest.text=text;latest.x=x;latest.y=y;return !std::exchange(queued,true);}
    bool Cursor(int cursor){std::scoped_lock lock(mutex);if(latest.cursor==cursor)return false;latest.cursor=cursor;return !std::exchange(queued,true);}
    PlatformUpdate Take(){std::scoped_lock lock(mutex);queued=false;return latest;}
};
}

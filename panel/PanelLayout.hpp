#pragma once
#include <algorithm>

namespace morphgui {
struct PanelRect {float x,y,w,h;};

inline PanelRect ContainPanel(PanelRect viewport,PanelRect panel){
    panel.w=(std::clamp)(panel.w,0.f,(std::max)(0.f,viewport.w));panel.h=(std::clamp)(panel.h,0.f,(std::max)(0.f,viewport.h));
    panel.x=(std::clamp)(panel.x,viewport.x,viewport.x+(std::max)(0.f,viewport.w-panel.w));
    panel.y=(std::clamp)(panel.y,viewport.y,viewport.y+(std::max)(0.f,viewport.h-panel.h));return panel;
}
}

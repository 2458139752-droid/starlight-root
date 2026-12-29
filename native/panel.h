#pragma once
#include "imgui.h"

namespace starlight {
struct Panel {
    bool flags[21]{true,false,false,false,false,false,false,false,false,false,true,true,false,false,false,true,true,true,true,true,false};
    float toggleT[21]{};
    float glow=.78f, expansion=0, idle=0, art=1;
    float tiltX=0, tiltY=0;
    float uiBounds[4]{0,0,0,0}; // last frame's screen-space UI bounding box
    int category=1, taps=0;
    bool open=true, quiet=false, compact=false, searching=false, askKeyboard=false, shift=false;
    bool quitRequested=false;
    bool gyroMode=false;           // off: static + draggable; on: sensor tilt
    bool recordMode=false;         // user toggle: record panel's own frames
    bool recording=false;          // actual encoder state (set by host)
    float recordSeconds=0;
    char recordMsg[160]{};         // transient toast (saved path / error)
    float recordMsgTimer=0;
    float offsetX=0, offsetY=0;    // drag offset from centred position (px)
    bool dragArmed=false, dragging=false, prevAnyItem=false;
    float dragStartX=0, dragStartY=0, dragBaseX=0, dragBaseY=0;
    bool chinese=true;
    char query[48]{};
    Panel();
    void reset();
    void draw(ImTextureID background, ImTextureID artwork, ImTextureID starflow = ImTextureID{});
};
}

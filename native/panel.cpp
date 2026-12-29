#include "panel.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <unordered_map>
#include "ytbl/GlassUI.h"

namespace starlight {
namespace {
constexpr float W=1120,H=550,pi=3.14159265f;
using Color=ImU32;
Color rgba(int r,int g,int b,float a=1){return IM_COL32(r,g,b,int(255*std::clamp(a,0.f,1.f)));}
const char* const labelsEn[21]={"Starlight","Play Time","Stardust","Frame Time","Tap Counter","Frame Rate","Shooting Stars","Chimes","Frame Graph","Today","Parallax","Paint Flow","Local Time","Coordinates","Constellations","Night Bloom","Dream Bells","Lens Charm","Soft Mist","Brush Glow","Drift"};
const char* const labelsZh[21]={"星光","运行时间","星尘","帧耗时","点击次数","帧率","流星","风铃","帧图","日期","视差","流光","时间","坐标","星座","夜花","梦铃","镜头光晕","柔雾","笔触微光","漂移"};
bool containsIgnoreCase(const char* label,const char* query){
    for(;*label;label++){
        const char* a=label; const char* b=query;
        while(*a && *b && std::tolower((unsigned char)*a)==std::tolower((unsigned char)*b)){++a;++b;}
        if(!*b)return true;
    }
    return false;
}
bool matches(const char* en,const char* zh,const char* query){
    return !*query || containsIgnoreCase(en,query) || containsIgnoreCase(zh,query);
}
enum Icon { Search, Grid, Window, Image, Wind, Note, Palette, Eye, Size, Reset, Minus, Power, Star, Up, Down };
struct Canvas {
    ImDrawList* dl; ImVec2 origin; float scale, opacity=1;
    bool warp=false; float ay=0, ax=0, pX=0, stroke=1.f;
    mutable float trigAy=1e9f, trigAx=1e9f, cosAy=1, sinAy=0, cosAx=1, sinAx=0;
    ImVec2 raw(float x,float y)const{return {origin.x+x*scale,origin.y+y*scale};}
    ImVec2 p(float x,float y)const{
        if(!warp) return raw(x,y);
        if(ay!=trigAy){trigAy=ay;cosAy=std::cos(ay);sinAy=std::sin(ay);}
        if(ax!=trigAx){trigAx=ax;cosAx=std::cos(ax);sinAx=std::sin(ax);}
        const float X=x-560.f,Y=y-275.f;
        const float x1=X*cosAy,z1=-X*sinAy;
        const float y2=Y*cosAx-z1*sinAx,z2=Y*sinAx+z1*cosAx;
        const float persp=800.f/(800.f+z2);
        return raw(560.f+x1*persp+pX,275.f+y2*persp);
    }
    Color shade(Color c)const{return (c&0xffffffu)|(Color(opacity*float(c>>24))<<24);}
    void line(float x,float y,float a,float b,Color c,float w=1.2f){dl->AddLine(p(x,y),p(a,b),shade(c),std::max(.7f,w*scale*stroke));}
    void poly(const ImVec2* points,int count,Color c,float w){if(count>1)dl->AddPolyline(points,count,shade(c),0,std::max(.7f,w*scale*stroke));}
    void rect(float x,float y,float w,float h,float r,Color c){dl->AddRectFilled(p(x,y),p(x+w,y+h),shade(c),r*scale);}
    void border(float x,float y,float w,float h,float r,Color c){dl->AddRect(p(x,y),p(x+w,y+h),shade(c),r*scale,0,std::max(.75f,scale*stroke));}
    void disk(float x,float y,float r,Color c){dl->AddCircleFilled(p(x,y),r*scale,shade(c));}
    void ring(float x,float y,float r,Color c,float w=1){dl->AddCircle(p(x,y),r*scale,shade(c),32,std::max(.65f,w*scale*stroke));}
    void arc(float x,float y,float r,float a,float b,Color c,float w){dl->PathArcTo(p(x,y),r*scale,a,b,24);dl->PathStroke(shade(c),0,std::max(.65f,w*scale*stroke));}
    // Button glass material: AKUN LiquidGlass-Cpp original code, copied
    // verbatim into native/ytbl/ + native/Android_draw/GlassBackend.cpp
    // (lgx::PillButton / lgx::Toggle, Shaders.cpp kPanelFragmentSource).
    // Nothing of the material is reimplemented or retuned here; this
    // adapter only feeds each existing control rectangle/circle to the
    // original component, with the panel's existing fill colour as the
    // host surface tint (as AKUN's DrawLgxButton does for danger/active).
    // lgx density is set so the original Toggle track width (64dp) equals
    // the existing 35-unit toggle width at the current canvas scale;
    // PillButton cornerRadiusDp is fed the existing corner radius in the
    // same units. Blur/lens/spectral/edge/glow-spring stay at the
    // component defaults, untouched.
    static lgx::PillButton& pillFor(const char* key){
        static std::unordered_map<std::string,lgx::PillButton> buttons;
        return buttons[key];
    }
    static lgx::Toggle& toggleFor(int index){
        static lgx::Toggle toggles[23]; // 0..20 features, 21 gyro, 22 record
        return toggles[index];
    }
    void syncGlassScale()const{ lgx::setScale(scale*35.f/64.f); }
    bool hoverGeo(float x,float y,float w,float h)const{
        const ImVec2 a=p(x,y), b=p(x+w,y+h), m=ImGui::GetIO().MousePos;
        return m.x>=std::min(a.x,b.x)&&m.x<=std::max(a.x,b.x)&&
               m.y>=std::min(a.y,b.y)&&m.y<=std::max(a.y,b.y);
    }
    static void unpack(Color c,int& r,int& g,int& b,float& a){
        r=int(c&0xff); g=int((c>>8)&0xff); b=int((c>>16)&0xff); a=float(c>>24)/255.f;
    }
    bool glassRect(const char* key,float x,float y,float w,float h,float r,Color fill,bool interactive=false){
        syncGlassScale();
        int fr,fg,fb; float fa; unpack(fill,fr,fg,fb,fa);
        lgx::PillButton& btn=pillFor(key);
        btn.label=nullptr;
        btn.textOn=false;
        btn.interactive=interactive;
        btn.shadowOn=false;
        btn.tinted=false;
        btn.surfaced=true;
        btn.surface=lgx::Rgba(fr/255.f,fg/255.f,fb/255.f,fa);
        btn.alphaScale=opacity;
        btn.cornerRadiusDp=(r>=std::min(w,h)*.5f-.01f)?-1.f:r*64.f/35.f;
        const ImVec2 a=p(x,y), b=p(x+w,y+h);
        return btn.draw(lgx::Box(std::min(a.x,b.x),std::min(a.y,b.y),
                                 std::max(a.x,b.x),std::max(a.y,b.y)));
    }
    bool glassDisk(const char* key,float x,float y,float r,Color fill,bool interactive=false){
        return glassRect(key,x-r,y-r,2*r,2*r,r,fill,interactive);
    }
    // Original lgx::Toggle at the existing toggle position: track width is
    // exactly the old 35 units (see syncGlassScale), centred on the old
    // 14-unit height; its own 64x28dp proportions make the track ~15.3
    // units tall. probeW extends only the hit box to the old row edge.
    bool glassToggle(int index,float x,float y,float probeW,bool& value){
        syncGlassScale();
        lgx::Toggle& tg=toggleFor(index);
        if(!tg.busy()&&tg.on!=value)tg.setOn(value,true);
        const ImVec2 a=p(x,y), b=p(x+probeW,y+14.f);
        const bool flipped=tg.draw(lgx::Box(std::min(a.x,b.x),std::min(a.y,b.y),
                                            std::max(a.x,b.x),std::max(a.y,b.y)));
        if(flipped)value=tg.on;
        return flipped;
    }
    void text(float x,float y,float size,Color c,const char* s){
        dl->AddText(ImGui::GetFont(),size*scale,p(x,y),shade(c),s);
    }
    void sparkle(float x,float y,float s,Color c){ImVec2 v[]={p(x,y-s),p(x+s*.28f,y-s*.28f),p(x+s,y),p(x+s*.28f,y+s*.28f),p(x,y+s),p(x-s*.28f,y+s*.28f),p(x-s,y),p(x-s*.28f,y-s*.28f)}; for(int i=0;i<8;i++)dl->AddTriangleFilled(p(x,y),v[i],v[(i+1)%8],shade(c));}
    bool hit(const char* id,float x,float y,float w,float h){ImGui::SetCursorScreenPos(p(x,y));return ImGui::InvisibleButton(id,{w*scale,h*scale});}
    void icon(Icon t,float x,float y,Color c){
        auto l=[&](float a,float b,float d,float e){line(x+a,y+b,x+d,y+e,c,1.35f);};
        auto r=[&](float a,float b,float w,float h){border(x+a,y+b,w,h,1.6f,c);};
        switch(t){
        case Search:ring(x-2,y-2,5,c,1.35f);l(2,2,7,7);break;
        case Grid:for(int i=0;i<4;i++)r(-7+(i%2)*8,-7+(i/2)*8,6,6);break;
        case Window:r(-7,-5,14,10);l(-7,-2,7,-2);l(-4,1,-1,1);break;
        case Image:r(-7,-6,14,12);l(-6,4,-2,0);l(-2,0,1,3);l(1,3,4,-1);l(4,-1,7,2);disk(x-2,y-3,1,c);break;
        case Wind:for(int i=0;i<3;i++){l(-8,-4+i*4,-1,-4+i*4);arc(x+1,y-4+i*4,2.1f,-1.7f,1.7f,c,1.2f);}break;
        case Note:l(-2,5,-2,-6);l(-2,-6,6,-8);l(6,-8,6,1);disk(x-4,y+5,2.7f,c);disk(x+4,y+1,2.7f,c);break;
        case Palette:arc(x,y,7,-.4f,5.2f,c,1.25f);for(int i=0;i<3;i++)disk(x-4+i*3,y-2-2*sin(i),1,c);l(3,5,1,3);break;
        case Eye:arc(x,y-5,10,.5f,2.64f,c,1.2f);arc(x,y+5,10,3.64f,5.78f,c,1.2f);ring(x,y,2.8f,c);break;
        case Size:for(int i:{-1,1})for(int j:{-1,1}){l(i*7,j*3,i*7,j*7);l(i*7,j*7,i*3,j*7);}break;
        case Reset:arc(x,y,6,-2.5f,2.5f,c,1.35f);l(-7,-5,-7,-1);l(-7,-1,-3,-1);break;
        case Minus:l(-6,0,6,0);break;
        case Power:arc(x,y,6,-1.06f,4.2f,c,1.25f);l(0,-8,0,-1);break;
        case Star:for(int i=0;i<10;i++){float a=-pi/2+i*pi/5,b=a+pi/5,r1=i%2?3:6,r2=i%2?6:3;l(cos(a)*r1,sin(a)*r1,cos(b)*r2,sin(b)*r2);}break;
        case Up:l(-5,2,0,-3);l(0,-3,5,2);break;
        case Down:l(-5,-2,0,3);l(0,3,5,-2);break;
        }
    }
    bool iconButton(const char* id,Icon t,float x,float y,bool on=false,float zoom=1.f){
        bool pressed=hit(id,x-19*zoom,y-17*zoom,38*zoom,34*zoom),hover=ImGui::IsItemHovered();
        const bool rail=std::strcmp(id,"rail")==0;
        // Rail icons float directly on the base art without a plate/fill.
        if(on||hover){for(int i=6;i>=2;i--)disk(x,y,(10+i*1.35f)*zoom,rgba(252,199,71,on?.035f:.019f));
            if(!rail)glassDisk(id,x,y,13*zoom,rgba(88,64,28,on?.84f:.44f));
            else ring(x,y,13*zoom,rgba(255,215,110,on?.91f:.64f),1.8f);
            arc(x,y,15*zoom,-2.8f,1.1f,rgba(250,220,133,.48f),1.2f);}
        const float prevStroke=stroke;
        if(rail) stroke=1.45f;
        icon(t,x,y,on?rgba(255,237,164):rgba(rail?230:198,rail?242:216,rail?255:239,rail?.98f:(hover?1.f:.75f)));
        stroke=prevStroke;
        return pressed;
    }
};
}

static ImVec2 catmullPoint(const ImVec2* p,int n,float u){
    u=std::clamp(u,0.f,1.f);
    const float pos=u*float(n-1);
    int i=int(pos);
    float t=pos-i;
    if(i>=n-1){i=n-2;t=1.f;}
    auto P=[&](int k)->ImVec2{return p[std::clamp(k,0,n-1)];};
    const ImVec2 p0=P(i-1),p1=P(i),p2=P(i+1),p3=P(i+2);
    auto cr=[&](float a,float b,float c,float d){
        return .5f*((2.f*b)+(-a+c)*t+(2.f*a-5.f*b+4.f*c-d)*t*t+(-a+3.f*b-3.f*c+d)*t*t*t);
    };
    return {cr(p0.x,p1.x,p2.x,p3.x),cr(p0.y,p1.y,p2.y,p3.y)};
}

static ImVec2 catmullNormal(const ImVec2* p,int n,float u){
    const ImVec2 a=catmullPoint(p,n,u-.005f), b=catmullPoint(p,n,u+.005f);
    const float dx=b.x-a.x, dy=b.y-a.y;
    const float len=std::sqrt(dx*dx+dy*dy);
    if(len<1e-4f) return {0.f,-1.f};
    return {-dy/len,dx/len};
}

Panel::Panel(){
    for(int i=0;i<21;i++) toggleT[i]=flags[i]?1.f:0.f;
}

void Panel::reset(){
    *this=Panel{};
}

void Panel::draw(ImTextureID background, ImTextureID artwork, ImTextureID starflow){
    ImGuiIO& io=ImGui::GetIO(); ImVec2 wh=io.DisplaySize;
    if(wh.x<2||wh.y<2)return;
    float dt=std::min(io.DeltaTime,.05f),time=float(ImGui::GetTime()); idle+=dt;
    expansion+=(float(open)-expansion)*std::min(1.f,dt*(open?5.2f:6.5f));
    art+=((quiet?.40f:1.f)-art)*std::min(1.f,dt*6);
    for(int i=0;i<21;i++){
        const float target=flags[i]?1.f:0.f;
        toggleT[i]+=(target-toggleT[i])*std::min(1.f,dt*12.f);
    }
    // Fit the panel to the screen: landscape height<=88% & width<=94%,
    // portrait width<=96%; keep the 1120:550 aspect, centred + drag offset.
    const float base=(wh.x>wh.y)?std::min(wh.x*.94f/W,wh.y*.88f/H)
                                :std::min(wh.x*.96f/W,wh.y*.88f/H);
    const float scaleFull=base*(compact?.87f:1.f);
    // No automatic sway/breathing. Tilt only in gyro mode.
    const float tiltXc=gyroMode?std::clamp(tiltX,-1.f,1.f):0.f;
    const float tiltYc=gyroMode?std::clamp(tiltY,-1.f,1.f):0.f;
    // Drag handling (gyro off): press on blank panel area, move>10px = drag.
    // Presses starting on a control (prevAnyItem) never arm dragging, so
    // clicks/sliders are unaffected. Works expanded and collapsed (orb).
    if(!gyroMode){
        const ImVec2 mp=io.MousePos;
        if(ImGui::IsMouseClicked(0) && !prevAnyItem &&
           mp.x>=uiBounds[0] && mp.x<=uiBounds[2] && mp.y>=uiBounds[1] && mp.y<=uiBounds[3]){
            dragArmed=true; dragging=false;
            dragStartX=mp.x; dragStartY=mp.y; dragBaseX=offsetX; dragBaseY=offsetY;
        }
        if(dragArmed && io.MouseDown[0]){
            const float dx=mp.x-dragStartX, dy=mp.y-dragStartY;
            if(!dragging && dx*dx+dy*dy>100.f) dragging=true;
            if(dragging){ offsetX=dragBaseX+dx; offsetY=dragBaseY+dy; }
        }
        if(!io.MouseDown[0]){ dragArmed=false; dragging=false; }
    } else { dragArmed=false; dragging=false; }
    // Clamp offset so the panel stays on screen.
    {
        const float pw=W*scaleFull, ph=H*scaleFull;
        const float cx=(wh.x-pw)*.5f, cy=(wh.y-ph)*.5f;
        offsetX=std::clamp(offsetX,-cx,std::max(-cx,wh.x-pw-cx));
        offsetY=std::clamp(offsetY,-cy,std::max(-cy,wh.y-ph-cy));
    }
    ImVec2 oFull{(wh.x-W*scaleFull)*.5f+offsetX,(wh.y-H*scaleFull)*.5f+offsetY};
    const float progress=std::clamp(expansion,0.f,1.f);
    const float eased=progress*progress*(3.f-2.f*progress);
    const float morph=.10f+.90f*eased;
    const ImVec2 orbFull{oFull.x+329.f*scaleFull,oFull.y+308.f*scaleFull};
    const float scale=scaleFull*morph;
    const ImVec2 o{orbFull.x-329.f*scale,orbFull.y-308.f*scale};
    ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize(wh);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});
    ImGui::Begin("Starlight surface",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse|ImGuiWindowFlags_NoBackground);
    Canvas c{ImGui::GetWindowDrawList(),o,scale};
    Canvas orb{ImGui::GetWindowDrawList(),oFull,scaleFull};
    constexpr bool useOriginalImage = false;
    float pX=tiltXc*26.f;
    c.warp=true;
    c.ay=tiltXc*0.50f;
    c.ax=tiltYc*0.36f;
    c.pX=pX;
    // Root overlay mode passes no backdrop: keep only the floating central
    // glass panel and leave the rest of the screen transparent.
    if(background){
        const float cover=std::max(wh.x/W,wh.y/H);
        const ImVec2 a{(wh.x-W*cover)/2,(wh.y-H*cover)/2};
        c.dl->AddImage(background,a,{a.x+W*cover,a.y+H*cover});
    }
    if(expansion>.014f){
        const float e=progress;
        const float revealW=std::max(1.f,(W+32.f)*scale*(.22f+.78f*eased));
        const ImVec2 revealLeft=c.raw(0,0);
        c.dl->PushClipRect({0,0},{std::min(wh.x,revealLeft.x+revealW),wh.y},false);
        const int tint=int(110+145*art);
        // Subdivide the texture into a grid of quads so every vertex gets the
        // exact same perspective projection as the ImGui controls. A single
        // four-corner quad linearly interpolates UVs and visibly bends the art
        // relative to the overlays on tilt.
        Canvas bg=c;
        bg.ay=c.ay*0.55f;
        bg.ax=c.ax*0.55f;
        bg.pX=c.pX*0.45f;
        bg.stroke=1.f;
        const int meshX=16,meshY=8;
        for(int my=0;my<meshY;my++){
            const float v0=my/float(meshY),v1=(my+1)/float(meshY);
            for(int mx=0;mx<meshX;mx++){
                const float u0=mx/float(meshX),u1=(mx+1)/float(meshX);
                const ImVec2 a=bg.p(u0*W,v0*H),b=bg.p(u1*W,v0*H),d=bg.p(u1*W,v1*H),e2=bg.p(u0*W,v1*H);
                c.dl->AddImageQuad(artwork,a,b,d,e2,{u0,v0},{u1,v0},{u1,v1},{u0,v1},rgba(tint,tint,tint,e));
            }
        }
        // Liquid-glass body sheen: re-draw the artwork mesh with faint
        // chromatic offsets (dispersion at the silhouette edge) and a white
        // lift, so the panel reads as glass over its own art. Same mesh,
        // same position; alpha comes from the artwork itself.
        {
            const float fringe=1.1f;
            for(int pass=0;pass<3;pass++){
                const float dx=(pass==0?-fringe:(pass==1?fringe:0.f));
                const Color tintC=(pass==0)?rgba(120,225,255,255):(pass==1)?rgba(255,205,110,255):rgba(255,255,255,255);
                const float passA=(pass==2?.10f:.07f)*e;
                for(int my=0;my<meshY;my++){
                    const float v0=my/float(meshY),v1=(my+1)/float(meshY);
                    for(int mx=0;mx<meshX;mx++){
                        const float u0=mx/float(meshX),u1=(mx+1)/float(meshX);
                        ImVec2 a=bg.p(u0*W,v0*H),b=bg.p(u1*W,v0*H),d=bg.p(u1*W,v1*H),e2=bg.p(u0*W,v1*H);
                        a.x+=dx*scale; b.x+=dx*scale; d.x+=dx*scale; e2.x+=dx*scale;
                        c.dl->AddImageQuad(artwork,a,b,d,e2,{u0,v0},{u1,v0},{u1,v1},{u0,v1},
                            (tintC&0xffffffu)|(Color(255*passA)<<24));
                    }
                }
            }
        }
        if(starflow && !useOriginalImage){
            // Realtime GLSL flow output: an offscreen texture rendered every
            // frame by the border shader in root_main, mapped onto the panel
            // silhouette with the same perspective as the artwork.
            for(int my=0;my<8;my++){
                const float v0=my/8.f, v1=(my+1)/8.f;
                for(int mx=0;mx<16;mx++){
                    const float u0=mx/16.f,u1=(mx+1)/16.f;
                    const ImVec2 a=bg.p(u0*W,v0*H),b=bg.p(u1*W,v0*H);
                    const ImVec2 d=bg.p(u1*W,v1*H),e2=bg.p(u0*W,v1*H);
                    c.dl->AddImageQuad(starflow,a,b,d,e2,{u0,v0},{u1,v0},{u1,v1},{u0,v1},rgba(255,255,255,e));
                }
            }
        }
        // Controls + flow shimmer float upward over the deeper background plane.
        c.origin.y+=4.2f*std::sin(time*1.75f);
        if(false && !useOriginalImage){
        // Liquid flow overlay. Each fibre is sampled on the same Catmull-Rom
        // outline that gives the painted panel its shape, then displaced along
        // the curve normal. Traveling pulses slide along those curved lanes, so
        // the motion hugs the top/bottom/left/right edges instead of crossing
        // the panel as rigid horizontal bars.
        const float fluid=art*e*std::clamp(.66f+glow*.66f,0.f,1.42f);
        static const ImVec2 edgeTop[]={{161,170},{219,132},{313,102},{395,105},{468,122},{552,119},{672,94},{755,100},{852,116},{942,120},{1020,102},{1060,77}};
        static const ImVec2 edgeBottom[]={{179,412},{235,442},{336,447},{426,438},{513,421},{606,439},{704,451},{803,448},{896,429},{966,390},{1010,337},{1070,239}};
        static const ImVec2 edgeRail[]={{261,89},{192,113},{151,157},{124,220},{126,303},{157,378},{212,425},{271,453}};
        static const ImVec2 edgeRight[]={{1060,77},{1020,120},{1008,170},{1035,210},{1070,239}};
        struct Edge { const ImVec2* p; int n; int lanes; };
        const Edge edges[]={{edgeTop,12,3},{edgeBottom,12,3},{edgeRail,8,2},{edgeRight,5,2}};
        ImVec2 pts[100];
        for(int ci=0;ci<4;ci++){
            const Edge& edge=edges[ci];
            auto waveAt=[&](float u,int lane){
                const float taper=std::sin(pi*std::clamp(u,0.f,1.f));
                const float a=std::sin(u*19.f-time*(3.0f+.36f*lane)+lane*1.7f+ci*1.4f);
                const float b=std::sin(u*41.f+time*(1.25f+.17f*lane)-lane*.8f+ci*.7f);
                return (8.5f*a+3.3f*b+(lane-1.5f)*.9f)*taper;
            };
            for(int k=0;k<edge.lanes;k++){
                for(int i=0;i<=96;i++){
                    const float u=i/96.f;
                    const ImVec2 q=catmullPoint(edge.p,edge.n,u);
                    const ImVec2 nrm=catmullNormal(edge.p,edge.n,u);
                    const float off=waveAt(u,k);
                    pts[i]=c.p(pX+q.x+nrm.x*off,q.y+nrm.y*off);
                }
                const Color col=(k%3==0)?rgba(255,217,126,.23f*fluid):rgba(104,183,252,.27f*fluid);
                c.poly(pts,97,col,1.05f+.22f*(k%2));
            }
            for(int k=0;k<edge.lanes;k+=2){
                const float speed=(.19f+.02f*k)*(((ci+k)%2)?-1.f:1.f);
                const float head=fmod(time*speed+ci*.27f+k*.41f+10.f,1.f);
                const float tailLen=.16f+.02f*k;
                const int seg=18;
                ImVec2 prev{};
                for(int i=0;i<=seg;i++){
                    const float t=i/float(seg);
                    const float u=std::clamp(head-tailLen*(1.f-t),0.f,1.f);
                    const ImVec2 q=catmullPoint(edge.p,edge.n,u);
                    const ImVec2 nrm=catmullNormal(edge.p,edge.n,u);
                    const float off=waveAt(u,k);
                    const ImVec2 sp=c.p(pX+q.x+nrm.x*off,q.y+nrm.y*off);
                    if(i>0){
                        const float fade=std::pow(t,1.7f);
                        const Color col=(k%4==0)?rgba(255,232,158,.62f*fade*fluid):rgba(150,220,255,.58f*fade*fluid);
                        c.dl->AddLine(prev,sp,c.shade(col),std::max(.7f,(1.25f+.45f*fade)*scale));
                    }
                    prev=sp;
                }
                const ImVec2 hp=catmullPoint(edge.p,edge.n,head);
                const ImVec2 hn=catmullNormal(edge.p,edge.n,head);
                const float hoff=waveAt(head,k);
                c.sparkle(hp.x+pX+hn.x*hoff,hp.y+hn.y*hoff,1.8f+.4f*std::sin(time*2.2f+k),rgba(255,236,169,.68f*fluid));
            }
        }
        // Fur-like short filaments: the border reads as thousands of soft
        // hair strands streaming along curved airflow, rather than lines.
        {
            // Fur belongs to the interior clouds and whirlpools, not the outline.
            const Edge furEdges[]={{edgeTop,12,1},{edgeBottom,12,1},{edgeRail,8,1},{edgeRight,5,1}};
            const int counts[]={0,0,0,0};
            auto frac=[](float v){return v-std::floor(v);};
            for(int ci=0;ci<4;ci++){
                const Edge& ed=furEdges[ci];
                for(int j=0;j<counts[ci];j++){
                    const float h1=frac(std::sin(ci*21.17f+j*12.9898f)*43758.5453f+1.f);
                    const float h2=frac(std::sin(ci*7.11f+j*78.233f)*15731.743f+1.f);
                    const float h3=frac(std::sin(ci*13.3f+j*39.346f)*24634.634f+1.f);
                    const float u=frac(j/float(counts[ci])+h1*.35f+ci*.09f);
                    const float uu=(ci==1)?1.f-u:u;
                    const ImVec2 base=catmullPoint(ed.p,ed.n,uu);
                    const ImVec2 nrm=catmullNormal(ed.p,ed.n,uu);
                    const float tangentX=-nrm.y,tangentY=nrm.x;
                    const float spread=(h1-.5f)*22.f;
                    const float len=3.5f+18.f*h2;
                    const float sg=(((ci==0||ci==3)?-1.f:1.f)*(frac(j*.381f)<.18f?-1.f:1.f));
                    const float phase=j*.173f+ci*2.1f;
                    const float sway=std::sin(time*(2.6f+h3*1.7f)+phase);
                    const float bend=(h3-.5f)*14.f+sway*8.f;
                    ImVec2 pnt[3];
                    pnt[0]=c.p(pX+base.x,base.y);
                    pnt[1]=c.p(pX+base.x+nrm.x*(spread+sg*len*.45f)+tangentX*sway*2.5f,
                                base.y+nrm.y*(spread+sg*len*.45f)+tangentY*sway*2.5f);
                    pnt[2]=c.p(pX+base.x+nrm.x*(spread+sg*len*(.8f+.2f*sway))+tangentX*(bend+sway*3.5f),
                                base.y+nrm.y*(spread+sg*len*(.8f+.2f*sway))+tangentY*(bend+sway*3.5f));
                    const float a=.17f+.29f*h2;
                    const Color col=(j%13==0)?rgba(250,216,133,(a+.09f*sway)*fluid)
                                             :((j%3)?rgba(106,177,249,a*fluid):rgba(178,231,255,a*.83f*fluid));
                    c.poly(pnt,3,col,.48f+.52f*h3);
                }
            }
            // Fur disabled: the reference has clear controls on a calm starry
            // background, not a hairy overlay over the labels.
            for(int j=0;j<0;j++){
                const float h1=frac(std::sin(j*12.9898f+3.17f)*43758.5453f+1.f);
                const float h2=frac(std::sin(j*4.8987f+7.13f)*15731.743f+1.f);
                const float h3=frac(std::sin(j*9.398f+2.71f)*24634.634f+1.f);
                const float h4=frac(std::sin(j*17.13f+1.27f)*10737.418f+1.f);
                const float by=138.f+280.f*h2;
                const float bx=392.f+660.f*h1;
                const float len=7.f+21.f*h3;
                const float phase=time*(1.4f+h4*1.3f)+j*.071f+bx*.015f;
                const float drift=std::sin(phase)*4.2f+std::cos(time*.9f+h3*5.f)*1.6f;
                const float curl=(h4-.5f)*12.f;
                const float dir=(h2>.58f?-1.f:1.f);
                ImVec2 pnt[3];
                pnt[0]=c.p(pX+bx,by+drift*.3f);
                pnt[1]=c.p(pX+bx+dir*len*.45f,by+drift*.62f+curl*.35f);
                pnt[2]=c.p(pX+bx+dir*len,by+drift+curl);
                const float a=.16f+.25f*h4;
                const Color col=(j%19==0)?rgba(255,215,131,(a+.07f*std::sin(phase))*fluid)
                                         :((j%3)?rgba(111,181,249,a*fluid):rgba(178,229,255,a*.80f*fluid));
                c.poly(pnt,3,col,.45f+.45f*h3);
            }
        }
        const float sunPulse=.5f+.25f*std::sin(time*2.1f);
        const float suns[][3]={{466,176,38},{334,308,26},{294,176,22},{229,265,18}};
        for(const auto& s:suns){
            c.ring(s[0]+pX,s[1],s[2]+5.f*sunPulse,rgba(255,210,98,.16f*fluid),1.2f+sunPulse);
            c.disk(s[0]+pX,s[1],s[2]*.55f,rgba(255,205,74,.035f*fluid*glow));
        }
        if(flags[11]||flags[2]||flags[6]||flags[14]){
            for(int i=0;i<104;i++){
                float x=210+fmod(i*84.93f+time*(flags[11]?4+i%6:0),813.f), y=109+fmod(i*82.12f,321.f);
                float intensity=(.50f+.48f*sin(i*7.13f+time*(1.1f+i%5*.17f)))*art*glow;
                if(i%12==0)c.sparkle(x,y,2.1f+sin(time+i)*.65f,rgba(255,218,122,intensity*.86f));
                else if(flags[2]||flags[11])c.disk(x,y,.4f+i%4*.20f,rgba(i%3?128:250,i%3?188:208,i%3?251:114,intensity*.48f));
            }
            if(flags[6]){float z=fmod(time*.26f,1.f);if(z<.61f){float x=910-z*530,y=139+z*99;c.line(x,y,x+37,y-9,rgba(195,225,249,(.61f-z)*.73f),1.4f);c.disk(x,y,1.4f,rgba(255,233,163,.67f));}}
            if(flags[14]){for(int j=0;j<4;j++)c.line(681+j*38,225+16*sin(j*1.8),719+j*38,225+16*sin((j+1)*1.8),rgba(145,186,238,.36f));}
        }
        if(flags[0]){for(int i=0;i<11;i++){float r=4+i*2.7f,pulse=.6f+.36f*sin(time*2.1f+i*.41f);c.ring(329,308,r,rgba(255,217,111,.11f*glow*pulse*art));}}
        }
        c.dl->PopClipRect();
    }
    if(!open || expansion<.995f){
        orb.opacity=std::clamp((1.f-progress)*1.5f,0.f,1.f);
        float pulse=.68f+.31f*sin(time*2.4f);
        for(int i=12;i>0;i--)orb.disk(329,308,10+i*2.9f,rgba(255,195,66,pulse*.022f));
        const bool orbClicked=orb.glassDisk("orb",329,308,12,rgba(255,209,71,.97f),!open);
        orb.sparkle(329,308,9,rgba(255,249,193));orb.ring(329,308,16,rgba(255,224,127,.51f));
        const bool orbMargin=!open && orb.hit("Reveal",296,275,66,66);
        if(!open && (orbClicked||orbMargin)){open=true;++taps;}
        if(!open)orb.text(309,341,12,rgba(194,214,238,.8f),chinese?"展开":"Open");
        if(!open){
            if(orb.hit("exit-compact",372,270,28,28)) quitRequested=true;
            orb.line(380,279,392,291,rgba(255,159,157,.95f),1.8f);
            orb.line(392,279,380,291,rgba(255,159,157,.95f),1.8f);
        }
    }
    if(open && expansion>.80f){
        c.opacity=std::clamp((expansion-.80f)*5,0.f,1.f);
        if(!useOriginalImage){
#if 0
        // Outer bracket rail: a thick crescent-shaped brace, detached from the
        // glass body by a clear gap. It has two rims, a filled blue/gold band,
        // internal hair-fibres and light ribbons (not a single line).
        {
            ImVec2 outer[56], inner[56], center[56];
            auto edge=[&](int i,float& ox,float& oy,float& ix,float& iy){
                const float t=-1.30f+2.60f*(i/55.f);
                ox=176.f-126.f*std::cos(t); oy=282.f+194.f*std::sin(t);
                ix=176.f-92.f*std::cos(t);  iy=282.f+178.f*std::sin(t);
                const float wig=4.6f*std::sin(t*6.f+time*3.0f)+2.0f*std::sin(t*11.f-time*1.8f);
                oy+=wig; iy+=wig*.65f;
            };
            for(int i=0;i<56;i++){
                float ox,oy,ix,iy; edge(i,ox,oy,ix,iy);
                outer[i]=c.p(ox,oy); inner[i]=c.p(ix,iy);
                center[i]=c.p((ox+ix)*.5f,(oy+iy)*.5f);
            }
            const float glowPulse=.68f+.32f*std::sin(time*3.1f);
            c.dl->AddPolyline(center,56,rgba(62,135,230,.27f*glowPulse),0,40.f*scale);
            for(int i=0;i<55;i++){
                // Deep blue body with two tonal strips for visible thickness.
                c.dl->AddQuadFilled(outer[i],outer[i+1],inner[i+1],inner[i],rgba(15,39,92,.76f));
                const ImVec2 o2a{outer[i].x*.77f+inner[i].x*.23f,outer[i].y*.77f+inner[i].y*.23f};
                const ImVec2 o2b{outer[i+1].x*.77f+inner[i+1].x*.23f,outer[i+1].y*.77f+inner[i+1].y*.23f};
                c.dl->AddQuadFilled(outer[i],outer[i+1],o2b,o2a,rgba(43,91,178,.50f));
                const ImVec2 i2a{inner[i].x*.80f+outer[i].x*.20f,inner[i].y*.80f+outer[i].y*.20f};
                const ImVec2 i2b{inner[i+1].x*.80f+outer[i+1].x*.20f,inner[i+1].y*.80f+outer[i+1].y*.20f};
                c.dl->AddQuadFilled(inner[i],inner[i+1],i2b,i2a,rgba(216,198,151,.22f));
            }
            c.poly(outer,56,rgba(134,200,255,.92f),3.8f);
            c.poly(inner,56,rgba(124,170,241,.68f),1.9f);
            c.poly(inner,56,rgba(249,225,157,.48f),.9f);
            // Hair-fibres running through the thickness of the bracket.
            for(int j=0;j<19;j++){
                ImVec2 lane[40];
                const float l=.12f+.76f*float((j*67%97)/97.f);
                const float spd=((j%2)?1.f:-1.f)*(1.15f+.085f*j);
                for(int i=0;i<40;i++){
                    const float t=-1.30f+2.60f*(i/39.f);
                    const float wig=4.6f*std::sin(t*6.f+time*3.0f)+2.0f*std::sin(t*11.f-time*1.8f);
                    const float ox=176.f-126.f*std::cos(t), oy=282.f+194.f*std::sin(t)+wig;
                    const float ix=176.f-92.f*std::cos(t),  iy=282.f+178.f*std::sin(t)+wig*.65f;
                    const float hair=std::sin(t*16.f+time*spd+j*1.9f)*1.7f;
                    lane[i]=c.p(ox+(ix-ox)*l+hair,oy+(iy-oy)*l+hair*.2f);
                }
                c.poly(lane,40,(j%6==0)?rgba(255,221,144,.46f):rgba(115,188,255,.42f),1.1f);
            }
            // Sliding glow ribbons along several depth lanes inside the brace.
            for(int m=0;m<6;m++){
                const float laneF=.20f+.20f*m;
                const float u=fmod(time*(.17f+.022f*m)+m*.29f+10.f,1.f);
                const int start=std::clamp(int((u-.16f)*55),0,55), end=std::clamp(int(u*55),0,55);
                for(int i=start;i<end && i<55;i++){
                    const float f=(i-start)/float(std::max(1,end-start));
                    const ImVec2 a{outer[i].x+(inner[i].x-outer[i].x)*laneF,outer[i].y+(inner[i].y-outer[i].y)*laneF};
                    const ImVec2 b{outer[i+1].x+(inner[i+1].x-outer[i+1].x)*laneF,outer[i+1].y+(inner[i+1].y-outer[i+1].y)*laneF};
                    c.dl->AddLine(a,b,(m%2)?rgba(255,234,170,.90f*f*glowPulse):rgba(173,232,255,.80f*f*glowPulse),std::max(.85f,(2.0f+2.0f*f)*scale));
                }
            }
            for(int m=0;m<10;m++){
                const float u=fmod(m*.097f+time*(.035f+.004f*m)+10.f,1.f);
                const float t=-1.30f+2.60f*u;
                const float wig=4.6f*std::sin(t*6.f+time*3.0f)+2.0f*std::sin(t*11.f-time*1.8f);
                const float ox=176.f-126.f*std::cos(t), oy=282.f+194.f*std::sin(t)+wig;
                const float ix=176.f-92.f*std::cos(t),  iy=282.f+178.f*std::sin(t)+wig*.65f;
                const float l=.18f+.64f*float((m*37%11)/11.f);
                c.sparkle(ox+(ix-ox)*l,oy+(iy-oy)*l,1.4f+.65f*std::sin(time*2.4f+m),rgba(255,236,176,.60f*glowPulse));
            }
            (void)edge;
        }
#endif
        const Icon nav[]={Search,Grid,Window,Image,Wind,Note,Palette};
        // Measured centerline of the crescent bracket in the new base art.
        // Spacing taken from the reference image; x follows the crescent
        // centreline of the new base art at each height.
        const float railX[]={130.f,105.f,96.f,90.f,93.f,109.f,136.f};
        const float railY[]={111.f,156.f,211.f,264.f,318.f,372.f,423.f};
        // Left rail buttons stay glued to the base art: same perspective as the
        // background plane, no extra floating bob or deeper parallax.
        Canvas left{c.dl,o,scale};
        left.opacity=c.opacity;
        left.warp=true;
        left.ay=c.ay*0.55f;
        left.ax=c.ax*0.55f;
        left.pX=c.pX*0.45f;
        for(int i=0;i<7;i++){
            ImGui::PushID(i);
            const float rx=railX[i], ry=railY[i];
            if(left.iconButton("rail",nav[i],rx,ry,i==0?searching:category==i,1.25f)){
                ++taps;
                if(i==0){searching=!searching;if(searching)category=1;else query[0]=0;}
                else {category=i;searching=false;query[0]=0;}
            }
            ImGui::PopID();
        }
        if(c.iconButton("dim",Eye,798,118,quiet)){quiet=!quiet;++taps;}
        if(c.iconButton("resize",Size,836,118,compact)){compact=!compact;++taps;}
        if(c.iconButton("reset",Reset,874,118)){reset();}
        if(c.iconButton("hide",Minus,912,118)){open=false;searching=false;++taps;}
        const bool exitHover=c.hoverGeo(962,141,94,40);
        const bool exitClicked=c.glassRect("exit",962,141,88,34,17,rgba(99,30,45,exitHover?.94f:.77f),true);
        const bool exitMargin=c.hit("exit-margin",962,141,94,40);
        if(exitClicked||exitMargin){
            quitRequested=true;++taps;
        }
        c.line(975,153,987,167,rgba(255,227,224,.96f),1.6f);
        c.line(987,153,975,167,rgba(255,227,224,.96f),1.6f);
        c.text(993,149,15,rgba(255,235,232,.96f),chinese?"退出":"Exit");
        if(searching){
            c.glassRect("search",174,151,192,34,17,rgba(6,17,38,.96f));
            c.text(188,159,14,rgba(211,227,247),*query?query:(chinese?"搜索":"Search"));
            if(c.hit("clear",335,151,31,34))query[0]=0;
            c.text(341,160,14,rgba(168,196,230),"x");
        }
        std::array<int,21> visible{}; int count=0;
        if(searching){for(int i=0;i<21;i++)if(matches(labelsEn[i],labelsZh[i],query))visible[count++]=i;}
        else if(category==1){for(int i=0;i<15;i++)visible[count++]=i;}
        else{
            constexpr int sections[5][6]={{0,5,3,8,1,4},{2,14,17,18,19,-1},{6,10,11,20,19,3},{7,16,1,13,-1,-1},{15,16,17,18,19,20}};
            for(int i:sections[std::clamp(category-2,0,4)])if(i>=0)visible[count++]=i;
        }
        // Two vertical columns inside the red box: 8 rows in the first column
        // and the rest in the second, leaving clear vertical breathing room.
        const float boxL=582.f,boxT=94.f,boxW=350.f,boxH=306.f;
        const float listTop=142.f,listBot=396.f;
        const int cols=count>1?2:1;
        const int rowsPerCol=(count+cols-1)/std::max(cols,1);
        const float colW=(boxW-24.f)/cols;
        float rowH=std::min(28.f,(listBot-listTop)/std::max(1,rowsPerCol));
        if(rowsPerCol>11)rowH=std::min(21.f,(listBot-listTop)/rowsPerCol);
        const float startY=listTop+((listBot-listTop)-rowsPerCol*rowH)*.5f;
        if(count==0)c.text(690,240,15,rgba(222,224,227,.87f),chinese?"没有找到匹配项":"No matching stars found");
        for(int n=0;n<count;n++){
            const int id=visible[n],col=n/rowsPerCol,row=n%rowsPerCol;
            const float x=boxL+12.f+col*colW,y=startY+row*rowH,w=colW-8.f;
            const bool compact=rowH<22.5f;
            ImGui::PushID(id);
            bool click=c.hit("feature",x,y-1,w-42.f,rowH-1),hover=c.hoverGeo(x,y,w,rowH-1.f);
            if(click){flags[id]=!flags[id];++taps;}
            if(hover)c.glassRect("row-hover",x,y,w,rowH-1.f,5,rgba(70,110,180,.30f));
            c.line(x+2,y+rowH-2,x+w-2,y+rowH-2,rgba(143,177,223,.20f));
            const float ypos=y+(rowH-(compact?12.5f:13.6f))*.5f;
            const float starX=x+8,starY=ypos+(compact?6.4f:7.f);
            if(flags[id])c.sparkle(starX,starY,compact?4.2f:4.8f,rgba(251,218,118,.95f));else c.icon(Star,starX,starY,rgba(158,183,219,.78f));
            c.text(x+17,ypos,compact?12.5f:13.6f,flags[id]?rgba(250,236,198):rgba(228,236,252,.98f),chinese?labelsZh[id]:labelsEn[id]);
            if(c.glassToggle(id,x+w-42,ypos+(compact?-.8f:1.0f),42.f,flags[id]))++taps;
            ImGui::PopID();
        }
        if(category==6&&!searching){
            c.text(448,382,13,rgba(220,227,241),chinese?"光晕":"Glow");
            const float left=508,right=869; c.line(left,392,right,392,rgba(117,154,215,.54f),2);c.line(left,392,left+glow*(right-left),392,rgba(230,197,105,.85f),2);
            c.glassDisk("glow-thumb",left+glow*(right-left),392,4,rgba(255,223,140));
            c.hit("glow-slider",left-8,375,right-left+16,33);
            if(ImGui::IsItemActive())glow=std::clamp((io.MousePos.x-c.p(left,0).x)/(scale*(right-left)),0.f,1.f);
        }
        if(c.iconButton("palette",Star,457,411,category==6)){category=category==6?1:6;searching=false;query[0]=0;++taps;}
        if(c.iconButton("collapse",Power,497,411)){quitRequested=true;++taps;}
        if(c.iconButton("previous",Up,796,411)){category=category==1?6:category-1;searching=false;++taps;}
        for(int i=0;i<3;i++){float x=825+i*22.f; if((category-1)%3==i)c.sparkle(x,411,4.4f,rgba(249,220,123));else c.disk(x,411,1.65f,rgba(177,199,231,.63f));}
        if(c.iconButton("next",Down,891,411)){category=category==6?1:category+1;searching=false;++taps;}
        // Language switch stays at the lower-left of the ribbon, far away
        // from the top-right window controls.
        if(c.glassRect("lang-zh",226,398,46,28,8,chinese?rgba(104,76,28,.94f):rgba(9,22,45,.82f),true)){chinese=true;++taps;}
        c.text(238,404,13.5f,rgba(255,240,200,chinese?1.f:.62f),"中文");
        if(c.glassRect("lang-en",274,398,40,28,8,chinese?rgba(9,22,45,.82f):rgba(104,76,28,.94f),true)){chinese=false;++taps;}
        c.text(285,404,13.5f,rgba(255,240,200,chinese?.62f:1.f),"EN");
        // Gyro mode toggle: off = static + drag to move; on = sensor tilt.
        const bool gyroLabel=c.hit("gyro-toggle",226,440,80,30);
        c.glassRect("gyro",226,440,128,30,9,gyroMode?rgba(104,76,28,.94f):rgba(9,22,45,.82f));
        c.text(240,447,13.5f,rgba(255,240,200,gyroMode?1.f:.75f),chinese?"陀螺仪":"Gyro");
        if(c.glassToggle(21,306,448,48.f,gyroMode))++taps;
        if(gyroLabel){gyroMode=!gyroMode;++taps;}
        // Self-recording toggle (panel records its own frames to MP4).
        const bool recordLabel=c.hit("record-toggle",226,478,80,30);
        c.glassRect("record",226,478,128,30,9,recordMode?rgba(104,28,36,.94f):rgba(9,22,45,.82f));
        if(recording)c.disk(240,493,4.5f,rgba(255,70,70));
        c.text(252,485,13.5f,rgba(255,240,200,recordMode?1.f:.75f),chinese?"录制":"Record");
        if(c.glassToggle(22,306,486,48.f,recordMode))++taps;
        if(recordLabel){recordMode=!recordMode;++taps;}
        char status[96]{}; size_t len=0;
        if(flags[4])len+=snprintf(status+len,sizeof status-len,chinese?"%d 点击   ":"%d taps   ",taps);
        if(flags[1]){int s=int(idle);len+=snprintf(status+len,sizeof status-len,"%02d:%02d   ",s/60,s%60);}
        if(flags[5])len+=snprintf(status+len,sizeof status-len,chinese?"%.0f 帧/秒   ":"%.0f FPS   ",io.Framerate);
        if(flags[3])len+=snprintf(status+len,sizeof status-len,"%.1f ms   ",io.DeltaTime*1000);
        if(flags[9]||flags[12]){static std::time_t cachedSec=0; static char dateBuf[32]{}; static int cachedMode=-1;
            const std::time_t now=std::time(nullptr); const int mode=(flags[9]?1:0)|(flags[12]?2:0);
            if(now!=cachedSec||mode!=cachedMode){cachedSec=now;cachedMode=mode;
                if(auto *lt=std::localtime(&now))std::strftime(dateBuf,sizeof dateBuf,mode==3?"%m-%d %H:%M":(mode==1?"%m-%d":"%H:%M"),lt);}
            len+=snprintf(status+len,sizeof status-len,"%s",dateBuf);}
        if(len)c.text(528,405,12.5f,rgba(156,188,234,.86f),status);
        if(searching){
            const char* lines[]={"qwertyuiop","asdfghjkl","zxcvbnm"};
            c.glassRect("keyboard",358,424,566,108,14,rgba(5,14,36,.95f));
            for(int row=0;row<3;row++){
                for(int col=0;lines[row][col];col++){
                    float x=368.f+col*43.f,y=430.f+row*32.f; char q=lines[row][col];char s[]={q,0};
                    ImGui::PushID(row*11+col);
                    if(c.glassRect(s,x,y,40,28,5,rgba(24,52,94,c.hoverGeo(x,y,40,28)?.98f:.84f),true)){const auto n=strlen(query);if(n<sizeof query-1){query[n]=q;query[n+1]=0;}}
                    c.text(x+15,y+4,15,rgba(211,229,250),s);ImGui::PopID();
                }
            }
            if(c.glassRect("backspace",807,430,105,28,5,rgba(33,62,107,.9f),true)){size_t l=strlen(query);if(l)query[l-1]=0;}c.text(chinese?847:826,436,13,rgba(211,229,250),chinese?"退格":"Backspace");
            if(c.glassRect("space",765,462,147,28,5,rgba(33,62,107,.9f),true)){size_t l=strlen(query);if(l<sizeof query-1){query[l]=' ';query[l+1]=0;}}c.text(chinese?826:815,467,13,rgba(211,229,250),chinese?"空格":"Space");
            if(c.glassRect("done",721,494,191,28,5,rgba(85,67,37,.9f),true)){searching=false;query[0]=0;}c.text(chinese?803:797,499,13,rgba(252,231,173),chinese?"完成":"Done");
        }
        } else {
            // Original-art mode: the texture already contains the complete
            // panel, bracket, icons and labels. Only invisible hit zones and a
            // few functional overlays are drawn here.
            const float railX[7]={107.f,74.f,66.f,61.f,61.f,77.f,111.f};
            const float railY[7]={99.f,152.f,222.f,281.f,347.f,409.f,478.f};
            for(int i=0;i<7;i++){
                ImGui::PushID(500+i);
                if(c.hit("railimg",railX[i]-19.f,railY[i]-19.f,38.f,38.f)){
                    ++taps;
                    if(i==0){searching=!searching;if(searching)category=1;else query[0]=0;}
                    else {category=i;searching=false;query[0]=0;}
                }
                ImGui::PopID();
            }
            if(c.hit("im-eye",830,104,42,40)){quiet=!quiet;++taps;}
            if(c.hit("im-size",882,104,40,40)){compact=!compact;++taps;}
            if(c.hit("im-reset",923,104,42,40)){reset();}
            if(c.hit("im-hide",966,104,44,40)){open=false;searching=false;++taps;}
            if(c.hit("im-prev",522,288,40,36)){category=category==1?6:category-1;searching=false;++taps;}
            if(c.hit("im-power",260,440,42,38)){quitRequested=true;++taps;}
            if(c.hit("im-next",476,288,40,36)){category=category==6?1:category+1;searching=false;++taps;}
            const int ids[5][3]={{0,5,10},{1,6,11},{2,7,12},{3,8,13},{4,9,14}};
            const float tx[3]={589.f,774.f,966.f}, ty[5]={207.f,249.f,291.f,333.f,375.f};
            for(int r=0;r<5;r++){
                for(int k=0;k<3;k++){
                    const int id=ids[r][k];
                    ImGui::PushID(700+r*3+k);
                    if(c.hit("im-toggle",tx[k]-28.f,ty[r]-16.f,56.f,32.f)){flags[id]=!flags[id];++taps;}
                    ImGui::PopID();
                }
            }
            // Language switch near the baked "切换" label (lower-left).
            c.rect(220,396,100,32,10,rgba(4,14,34,.93f));
            if(c.hit("im-zh",224,399,45,26)){chinese=true;++taps;}
            c.rect(224,399,45,26,7,chinese?rgba(97,71,27,.95f):rgba(11,24,49,.85f));
            c.text(235,404,13,rgba(255,240,200,chinese?1.f:.62f),"中文");
            if(c.hit("im-en",271,399,42,26)){chinese=false;++taps;}
            c.rect(271,399,42,26,7,chinese?rgba(11,24,49,.85f):rgba(97,71,27,.95f));
            c.text(282,404,13,rgba(255,240,200,chinese?.62f:1.f),"EN");
            // Functional exit pill at the upper-right.
            if(c.hit("im-exit",1010,70,96,36)){quitRequested=true;++taps;}
            const bool hovExit=ImGui::IsItemHovered();
            c.rect(1010,70,88,32,16,rgba(105,29,44,hovExit?.95f:.80f));
            c.border(1010,70,88,32,16,rgba(255,154,157,hovExit?.98f:.80f));
            c.line(1022,80,1034,94,rgba(255,232,228,.97f),1.6f);
            c.line(1034,80,1022,94,rgba(255,232,228,.97f),1.6f);
            c.text(1040,78,14,rgba(255,238,234,.97f),chinese?"退出":"Exit");
            if(searching){
                c.rect(174,151,192,34,17,rgba(6,17,38,.96f));
                c.border(174,151,192,34,17,rgba(118,161,219,.58f));
                c.text(188,159,14,rgba(211,227,247),*query?query:(chinese?"搜索":"Search"));
                if(c.hit("im-clear",335,151,31,34))query[0]=0;
                c.text(341,160,14,rgba(168,196,230),"x");
                const char* lines[]={"qwertyuiop","asdfghjkl","zxcvbnm"};
                c.rect(358,424,566,108,14,rgba(5,14,36,.96f));
                c.border(358,424,566,108,14,rgba(141,183,241,.49f));
                for(int row=0;row<3;row++)for(int col=0;lines[row][col];col++){
                    float x=368.f+col*43.f,y=430.f+row*32.f; char q=lines[row][col];char s[]={q,0};
                    ImGui::PushID(row*11+col);
                    if(c.hit("im-key",x,y,40,28)){const auto n=strlen(query);if(n<sizeof query-1){query[n]=q;query[n+1]=0;}}
                    c.rect(x,y,40,28,5,rgba(24,52,94,ImGui::IsItemHovered()?.98f:.84f));c.text(x+15,y+4,15,rgba(211,229,250),s);ImGui::PopID();
                }
                if(c.hit("im-backspace",807,430,105,28)){size_t l=strlen(query);if(l)query[l-1]=0;}c.rect(807,430,105,28,5,rgba(33,62,107,.9f));c.text(chinese?847:826,436,13,rgba(211,229,250),chinese?"退格":"Backspace");
                if(c.hit("im-space",765,462,147,28)){size_t l=strlen(query);if(l<sizeof query-1){query[l]=' ';query[l+1]=0;}}c.rect(765,462,147,28,5,rgba(33,62,107,.9f));c.text(chinese?826:815,467,13,rgba(211,229,250),chinese?"空格":"Space");
                if(c.hit("im-done",721,494,191,28)){searching=false;query[0]=0;}c.rect(721,494,191,28,5,rgba(85,67,37,.9f));c.text(chinese?803:797,499,13,rgba(252,231,173),chinese?"完成":"Done");
            }
        }
    }
    // Record the transformed UI bounds so the root touch handler consumes
    // exactly the visible panel and bracket (including 3D sway), not a fixed
    // rectangle that drifts away when the panel tilts.
    {
        float minX=1e9f,minY=1e9f,maxX=-1e9f,maxY=-1e9f;
        auto expand=[&](float x,float y){ImVec2 q{std::min(std::max(x,0.f),wh.x),std::min(std::max(y,0.f),wh.y)};
            minX=std::min(minX,q.x); minY=std::min(minY,q.y); maxX=std::max(maxX,q.x); maxY=std::max(maxY,q.y);};
        if(open && expansion>.05f){
            const float xs[]={0,W}; const float ys[]={0,H};
            for(float x:xs)for(float y:ys){const ImVec2 q=c.p(x,y); expand(q.x,q.y);}
            for(float y:{70.f,282.f,498.f}){const ImVec2 q=c.p(46.f,y); expand(q.x,q.y);}
            for(float x:{280.f,600.f,1120.f}){const ImVec2 q=c.p(x,548.f); expand(q.x,q.y);}
            if(maxX>minX){uiBounds[0]=std::max(0.f,minX-12.f); uiBounds[1]=std::max(0.f,minY-12.f);
                uiBounds[2]=std::min(wh.x,maxX+12.f); uiBounds[3]=std::min(wh.y,maxY+12.f);}
        } else {
            for(float x:{284.f,410.f})for(float y:{260.f,365.f}){const ImVec2 q=orb.raw(x,y); expand(q.x,q.y);}
            uiBounds[0]=std::max(0.f,minX-12.f); uiBounds[1]=std::max(0.f,minY-12.f);
            uiBounds[2]=std::min(wh.x,maxX+12.f); uiBounds[3]=std::min(wh.y,maxY+12.f);
        }
    }
    // Recording indicator + toast at the screen's top-left corner, outside
    // the panel crop area so they normally stay out of the recorded video.
    if(recordMsgTimer>0)recordMsgTimer-=dt;
    {
        ImDrawList* fg=ImGui::GetWindowDrawList();
        if(recording){
            const float blink=.55f+.45f*std::sin(time*6.f);
            fg->AddCircleFilled({36,36},10,rgba(255,60,60,blink));
            char buf[32]; const int s=int(recordSeconds);
            snprintf(buf,sizeof buf,"REC %02d:%02d",s/60,s%60);
            fg->AddText(ImGui::GetFont(),30,{56,20},rgba(255,235,235),buf);
        }
        if(recordMsgTimer>0&&recordMsg[0]){
            const ImVec2 ts=ImGui::GetFont()->CalcTextSizeA(26,1e9f,0,recordMsg);
            fg->AddRectFilled({16,58},{40+ts.x,58+ts.y+16},rgba(5,14,36,.92f),10);
            fg->AddText(ImGui::GetFont(),26,{28,66},rgba(255,240,200),recordMsg);
        }
    }
    prevAnyItem=ImGui::IsAnyItemHovered()||ImGui::IsAnyItemActive();
    ImGui::End();ImGui::PopStyleVar();
}
}

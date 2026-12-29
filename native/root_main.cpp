// Standalone root executable: no APK, no Activity, no JS engine.
// Creates its own SurfaceControl-backed ANativeWindow via private libgui symbols
// (compiled with NDK; origin header: AFan4724's AndroidSurfaceImgui-Enhanced,
// MIT license) and renders Dear ImGui using OpenGL ES 3.
#include "panel.h"
#include "recorder.h"
#include "font_glyphs.h"
#include "touch_input.h"
#include "surface/ANativeWindowCreator.h"
#include "imgui_impl_opengl3.h"
#include "glass/GlassBackend.h"
#include "ytbl/GlassUI.h"

#include <android/log.h>
#include <android/looper.h>
#include <android/sensor.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

extern "C" const unsigned char assets_panel_start[];
extern "C" const unsigned char assets_panel_end[];
extern "C" const unsigned char assets_flow_start[];
extern "C" const unsigned char assets_flow_end[];
extern "C" const unsigned char assets_font_start[];
extern "C" const unsigned char assets_font_end[];
extern "C" const unsigned char assets_cjk_start[];
extern "C" const unsigned char assets_cjk_end[];

namespace {
constexpr const char* kTag = "StarlightRoot";
std::atomic<bool> running{true};
void on_signal(int) { running = false; }

struct GyroInput {
    ASensorManager* manager = nullptr;
    ASensorEventQueue* queue = nullptr;
    const ASensor* sensor = nullptr;
    int type = 0;
    float x = 0, y = 0, pitch = 0, roll = 0;
    bool gotEvent = false;

    bool init() {
        ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
        manager = ASensorManager_getInstance();
        if (!manager) { std::fprintf(stderr, "[gyro] no sensor manager\n"); return false; }
        sensor = ASensorManager_getDefaultSensor(manager, ASENSOR_TYPE_GYROSCOPE);
        if (sensor) {
            type = ASENSOR_TYPE_GYROSCOPE;
        } else {
            sensor = ASensorManager_getDefaultSensor(manager, ASENSOR_TYPE_ACCELEROMETER);
            if (sensor) type = ASENSOR_TYPE_ACCELEROMETER;
        }
        if (!sensor) { std::fprintf(stderr, "[gyro] no gyroscope or accelerometer\n"); return false; }
        queue = ASensorManager_createEventQueue(manager, ALooper_forThread(), 0, nullptr, nullptr);
        if (!queue) { std::fprintf(stderr, "[gyro] createEventQueue failed\n"); return false; }
        if (ASensorEventQueue_enableSensor(queue, sensor) < 0) {
            std::fprintf(stderr, "[gyro] enableSensor failed\n");
            return false;
        }
        ASensorEventQueue_setEventRate(queue, sensor, 16667);
        std::fprintf(stderr, "[gyro] %s type=%d enabled\n", ASensor_getName(sensor), type);
        return true;
    }
    void poll(float dt) {
        if (!queue) return;
        ASensorEvent ev{};
        while (ASensorEventQueue_getEvents(queue, &ev, 1) > 0) {
            if (ev.type != type) continue;
            if (!gotEvent) {
                gotEvent = true;
                std::fprintf(stderr, "[gyro] first event data=%.3f,%.3f,%.3f\n",
                             ev.data[0], ev.data[1], ev.data[2]);
            }
            if (type == ASENSOR_TYPE_GYROSCOPE) {
                pitch += ev.data[0] * dt * 1.7f;
                roll += ev.data[1] * dt * 1.7f;
                pitch = std::clamp(pitch, -.65f, .65f);
                roll = std::clamp(roll, -.65f, .65f);
            } else {
                roll += (-ev.acceleration.x / 9.81f - roll) * std::min(1.f, dt * 4.f);
                pitch += (-ev.acceleration.y / 9.81f - pitch) * std::min(1.f, dt * 4.f);
            }
        }
        if (type == ASENSOR_TYPE_GYROSCOPE) {
            pitch *= std::exp(-dt * 0.55f);
            roll *= std::exp(-dt * 0.55f);
        }
        const float tx = std::clamp(roll / .65f, -1.f, 1.f);
        const float ty = std::clamp(pitch / .65f, -1.f, 1.f);
        x += (tx - x) * std::min(1.f, dt * 10.f);
        y += (ty - y) * std::min(1.f, dt * 10.f);
    }
    void close() {
        if (queue) {
            if (sensor) ASensorEventQueue_disableSensor(queue, sensor);
            if (manager) ASensorManager_destroyEventQueue(manager, queue);
            queue = nullptr;
        }
    }
};

// Listens (read-only, no EVIOCGRAB) for volume key presses so the panel can
// be toggled show/hide. Not grabbing keeps system volume adjustment working.
struct VolumeKeys {
    std::vector<int> fds;
    std::chrono::steady_clock::time_point lastToggle{};

    static bool bitSet(const unsigned long* bits, int n) {
        return (bits[n / (8 * sizeof(unsigned long))] >> (n % (8 * sizeof(unsigned long)))) & 1UL;
    }
    void init() {
        DIR* dir = opendir("/dev/input");
        if (!dir) {
            std::fprintf(stderr, "[volkey] open /dev/input failed: %s\n", strerror(errno));
            return;
        }
        while (dirent* entry = readdir(dir)) {
            if (strncmp(entry->d_name, "event", 5) != 0) continue;
            std::string path = std::string("/dev/input/") + entry->d_name;
            int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) continue;
            unsigned long keyBits[(KEY_MAX + 8 * sizeof(unsigned long)) / (8 * sizeof(unsigned long))]{};
            if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keyBits)), keyBits) < 0 ||
                (!bitSet(keyBits, KEY_VOLUMEUP) && !bitSet(keyBits, KEY_VOLUMEDOWN))) {
                ::close(fd);
                continue;
            }
            char name[128]{};
            ioctl(fd, EVIOCGNAME(sizeof(name)), name);
            std::fprintf(stderr, "[volkey] listening %s name=%s\n", path.c_str(), name);
            // Drop anything already queued so we don't toggle on stale events.
            input_event ev[64];
            while (read(fd, ev, sizeof(ev)) > 0) {}
            fds.push_back(fd);
        }
        closedir(dir);
        if (fds.empty())
            std::fprintf(stderr, "[volkey] no volume-key device found; toggle unavailable\n");
        std::fflush(stderr);
    }
    // Returns true once per accepted press (value=1 only, 300 ms debounce).
    bool pollToggle() {
        bool pressed = false;
        for (int fd : fds) {
            input_event ev[64];
            ssize_t got;
            while ((got = read(fd, ev, sizeof(ev))) > 0) {
                const size_t count = static_cast<size_t>(got) / sizeof(input_event);
                for (size_t i = 0; i < count; ++i) {
                    if (ev[i].type == EV_KEY && ev[i].value == 1 &&
                        (ev[i].code == KEY_VOLUMEUP || ev[i].code == KEY_VOLUMEDOWN))
                        pressed = true;
                }
            }
        }
        if (!pressed) return false;
        const auto now = std::chrono::steady_clock::now();
        if (now - lastToggle < std::chrono::milliseconds(300)) return false;
        lastToggle = now;
        return true;
    }
    void close() {
        for (int fd : fds) ::close(fd);
        fds.clear();
    }
};

struct RootSurface {
    ANativeWindow* window = nullptr;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    GLuint backdrop = 0;
    GLuint artwork = 0;
    GLuint starflow = 0;
    GLuint flowFbo = 0, paintTex = 0, maskTex = 0, flowProg = 0, flowVao = 0, flowVbo = 0;
    GLint uPaint = -1, uMask = -1, uTime = -1, uTilt = -1;
    bool imguiReady = false;
    int width = 0, height = 0, rotation = 0;
    android::ANativeWindowCreator::DisplayInfo displayInfo{};
};

GLuint uploadTexture(const unsigned char* pixels, size_t bytes, int width, int height) {
    if (!pixels || bytes != static_cast<size_t>(width) * height * 4u) return 0;
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glGenerateMipmap(GL_TEXTURE_2D);
    // Anisotropic filtering keeps the HD art crisp at grazing tilt angles.
    GLfloat maxAniso = 0.f;
    glGetFloatv(0x84FF /*GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT*/, &maxAniso);
    if (maxAniso > 1.f)
        glTexParameterf(GL_TEXTURE_2D, 0x84FE /*GL_TEXTURE_MAX_ANISOTROPY_EXT*/,
                        maxAniso < 4.f ? maxAniso : 4.f);
    if (glGetError() != GL_NO_ERROR) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "glTexImage2D failed");
        glDeleteTextures(1, &texture);
        return 0;
    }
    return texture;
}

const char* kFlowVert = R"GLSL(#version 300 es
layout(location=0) in vec2 aPos;
out vec2 vUv;
void main(){ vUv=aPos*0.5+0.5; gl_Position=vec4(aPos,0.0,1.0); }
)GLSL";

const char* kFlowFrag = R"GLSL(#version 300 es
precision highp float;
in vec2 vUv;
out vec4 fragColor;
uniform sampler2D uArt;
uniform sampler2D uFlow;
uniform float uTime;
uniform vec2 uTilt;
void main(){
    vec3 f=texture(uFlow,vUv).rgb;
    vec2 dir=f.rg*2.0-1.0;
    float m=f.b;
    float dl=length(dir);
    dir = dl>0.01 ? dir/dl : vec2(0.0);
    const float L=0.012;
    const float period=0.34;
    float shift=fract(uTime/period)*L;
    float w=shift/L;
    vec2 offA=dir*(shift*m);
    vec2 offB=dir*((shift-L)*m);
    vec4 base=texture(uArt,vUv);
    vec4 a=texture(uArt,clamp(vUv-offA,vec2(0.001),vec2(0.999)));
    vec4 b=texture(uArt,clamp(vUv-offB,vec2(0.001),vec2(0.999)));
    vec4 col=mix(base,mix(a,b,w),m);
    // Genuine 3D cue: directional lighting across the flat art changes with
    // tilt (replaces the old black drop shadow).
    float lum=1.0+0.16*(uTilt.x*(vUv.x-0.5)*2.0)-0.10*(uTilt.y*(vUv.y-0.5)*2.0);
    col.rgb*=clamp(lum,0.78,1.22);
    fragColor=col;
}
)GLSL";

GLuint compileGlShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = GL_FALSE;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024]{};
        glGetShaderInfoLog(sh, sizeof log, nullptr, log);
        __android_log_print(ANDROID_LOG_ERROR, kTag, "flow shader compile failed: %s", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

void destroyFlow(RootSurface& s) {
    if (s.flowProg) glDeleteProgram(s.flowProg);
    if (s.flowVbo) glDeleteBuffers(1, &s.flowVbo);
    if (s.flowVao) glDeleteVertexArrays(1, &s.flowVao);
    if (s.flowFbo) glDeleteFramebuffers(1, &s.flowFbo);
    if (s.starflow) glDeleteTextures(1, &s.starflow);
    if (s.paintTex) glDeleteTextures(1, &s.paintTex);
    if (s.maskTex) glDeleteTextures(1, &s.maskTex);
    s.flowProg = s.flowVbo = s.flowVao = s.flowFbo = 0;
    s.starflow = s.paintTex = s.maskTex = 0;
    s.uPaint = s.uMask = s.uTime = s.uTilt = -1;
}

bool createFlowPipeline(RootSurface& s) {
    s.maskTex = uploadTexture(assets_flow_start,
        static_cast<size_t>(assets_flow_end - assets_flow_start), 1120, 550);
    if (!s.maskTex) {
        __android_log_print(ANDROID_LOG_WARN, kTag, "flow field texture failed");
        destroyFlow(s);
        return false;
    }
    GLuint vs = compileGlShader(GL_VERTEX_SHADER, kFlowVert);
    GLuint fs = compileGlShader(GL_FRAGMENT_SHADER, kFlowFrag);
    if (!vs || !fs) { if (vs) glDeleteShader(vs); if (fs) glDeleteShader(fs); destroyFlow(s); return false; }
    s.flowProg = glCreateProgram();
    glAttachShader(s.flowProg, vs);
    glAttachShader(s.flowProg, fs);
    glLinkProgram(s.flowProg);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint linked = GL_FALSE;
    glGetProgramiv(s.flowProg, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[1024]{};
        glGetProgramInfoLog(s.flowProg, sizeof log, nullptr, log);
        __android_log_print(ANDROID_LOG_ERROR, kTag, "flow program link failed: %s", log);
        destroyFlow(s);
        return false;
    }
    s.uPaint = glGetUniformLocation(s.flowProg, "uArt");
    s.uMask = glGetUniformLocation(s.flowProg, "uFlow");
    s.uTime = glGetUniformLocation(s.flowProg, "uTime");
    s.uTilt = glGetUniformLocation(s.flowProg, "uTilt");

    static const float quad[] = {
        -1.f, -1.f, 1.f, -1.f, -1.f, 1.f,
        -1.f, 1.f, 1.f, -1.f, 1.f, 1.f,
    };
    glGenVertexArrays(1, &s.flowVao);
    glGenBuffers(1, &s.flowVbo);
    glBindVertexArray(s.flowVao);
    glBindBuffer(GL_ARRAY_BUFFER, s.flowVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glBindVertexArray(0);

    glGenTextures(1, &s.starflow);
    glBindTexture(GL_TEXTURE_2D, s.starflow);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1120, 550, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffers(1, &s.flowFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s.flowFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s.starflow, 0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "flow framebuffer incomplete: 0x%x", status);
        destroyFlow(s);
        return false;
    }
    __android_log_print(ANDROID_LOG_INFO, kTag, "flow shader pipeline ready");
    return true;
}

void renderFlowFrame(RootSurface& s, float time, float tiltX, float tiltY) {
    if (!s.flowFbo || !s.flowProg) return;
    glBindFramebuffer(GL_FRAMEBUFFER, s.flowFbo);
    glViewport(0, 0, 1120, 550);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glUseProgram(s.flowProg);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s.artwork);
    glUniform1i(s.uPaint, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s.maskTex);
    glUniform1i(s.uMask, 1);
    glUniform1f(s.uTime, time);
    glUniform2f(s.uTilt, tiltX, tiltY);
    glBindVertexArray(s.flowVao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void destroySurface(RootSurface& s) {
    if (s.imguiReady) {
        if (s.display != EGL_NO_DISPLAY && s.surface != EGL_NO_SURFACE &&
            s.context != EGL_NO_CONTEXT)
            eglMakeCurrent(s.display, s.surface, s.surface, s.context);
        glass_host::Shutdown();
        ImGui_ImplOpenGL3_Shutdown();
        ImGui::DestroyContext();
        s.imguiReady = false;
    }
    if (s.display != EGL_NO_DISPLAY) {
        if (s.context != EGL_NO_CONTEXT && s.surface != EGL_NO_SURFACE)
            eglMakeCurrent(s.display, s.surface, s.surface, s.context);
        destroyFlow(s);
        if (s.backdrop) glDeleteTextures(1, &s.backdrop);
        if (s.artwork) glDeleteTextures(1, &s.artwork);
        s.backdrop = s.artwork = 0;
        eglMakeCurrent(s.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (s.context != EGL_NO_CONTEXT) eglDestroyContext(s.display, s.context);
        if (s.surface != EGL_NO_SURFACE) eglDestroySurface(s.display, s.surface);
        eglTerminate(s.display);
    }
    s.display = EGL_NO_DISPLAY;
    s.surface = EGL_NO_SURFACE;
    s.context = EGL_NO_CONTEXT;
    if (s.window) {
        android::ANativeWindowCreator::Destroy(s.window);
        s.window = nullptr;
    }
}

bool createSurface(RootSurface& s, const android::ANativeWindowCreator::DisplayInfo& info) {
    s.window = android::ANativeWindowCreator::Create("Starlight", info.width, info.height, false);
    if (!s.window) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "ANativeWindowCreator::Create returned null");
        return false;
    }
    s.width = info.width;
    s.height = info.height;
    s.rotation = info.orientation;
    s.displayInfo = info;
    __android_log_print(ANDROID_LOG_INFO, kTag, "surface %dx%d rotation=%d", s.width, s.height, s.rotation);
    std::fprintf(stderr, "[surface] %dx%d rotation=%d\n", s.width, s.height, s.rotation);
    std::fflush(stderr);

    s.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (s.display == EGL_NO_DISPLAY || eglInitialize(s.display, nullptr, nullptr) != EGL_TRUE) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "eglInitialize failed");
        destroySurface(s);
        return false;
    }
    const EGLint attrs[] = {
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_NONE
    };
    EGLConfig config = nullptr;
    EGLint count = 0;
    if (eglChooseConfig(s.display, attrs, &config, 1, &count) != EGL_TRUE || count < 1) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "eglChooseConfig failed");
        destroySurface(s);
        return false;
    }
    EGLint visual = 0;
    eglGetConfigAttrib(s.display, config, EGL_NATIVE_VISUAL_ID, &visual);
    ANativeWindow_setBuffersGeometry(s.window, s.width, s.height, visual);
    const EGLint contextAttrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    s.context = eglCreateContext(s.display, config, EGL_NO_CONTEXT, contextAttrs);
    s.surface = eglCreateWindowSurface(s.display, config, s.window, nullptr);
    if (s.context == EGL_NO_CONTEXT || s.surface == EGL_NO_SURFACE ||
        eglMakeCurrent(s.display, s.surface, s.surface, s.context) != EGL_TRUE) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "EGL ES3 context/surface setup failed");
        destroySurface(s);
        return false;
    }
    eglSwapInterval(s.display, 1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.Alpha = 1.0f;
    style.WindowRounding = 0;
    style.WindowBorderSize = 0;
    style.FrameRounding = 7;
    style.GrabRounding = 8;
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, 0);
    style.Colors[ImGuiCol_Text] = ImVec4(.86f, .89f, .94f, 1);
    style.Colors[ImGuiCol_Button] = ImVec4(.10f, .22f, .40f, .65f);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(.24f, .43f, .68f, .75f);
    style.Colors[ImGuiCol_ButtonActive] = ImVec4(.34f, .48f, .66f, .90f);

    // Noto Sans CJK SC subset (assets/SansSC.ttf, OFL 1.1) at 48px atlas:
    // panel text is drawn at ~13.5 units * ~2.2 scale = ~30px on a phone,
    // so the old 15px serif atlas was upscaled 2x and looked blurry.
    // 48px glyphs downscale crisply; positions/sizes in panel.cpp unchanged.
    const size_t fontBytes = static_cast<size_t>(assets_font_end - assets_font_start);
    bool fontOk = false;
    if (fontBytes > 12 && fontBytes < 4 * 1024 * 1024) {
        void* fontMemory = IM_ALLOC(fontBytes);
        if (fontMemory) {
            std::memcpy(fontMemory, assets_font_start, fontBytes);
            ImFontConfig cfg;
            cfg.SizePixels = 48.0f;
            cfg.OversampleH = 2;
            cfg.OversampleV = 2;
            cfg.FontDataOwnedByAtlas = true;
            fontOk = io.Fonts->AddFontFromMemoryTTF(fontMemory, static_cast<int>(fontBytes),
                                                    48.0f, &cfg, kStarlightGlyphRanges) != nullptr;
            if (!fontOk) IM_FREE(fontMemory);
        }
    }
    if (!fontOk) io.Fonts->AddFontDefault();

    if (!ImGui_ImplOpenGL3_Init("#version 300 es")) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "ImGui_ImplOpenGL3_Init failed");
        ImGui::DestroyContext();
        destroySurface(s);
        return false;
    }
    s.imguiReady = true;
    s.artwork = uploadTexture(assets_panel_start, static_cast<size_t>(assets_panel_end - assets_panel_start), 2240, 1100);
    if (!s.artwork) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "artwork texture upload failed");
        destroySurface(s);
        return false;
    }
    if (!createFlowPipeline(s))
        __android_log_print(ANDROID_LOG_WARN, kTag, "flow shader unavailable; border stays vector-only");
    // AKUN LiquidGlass-Cpp (native/ytbl, copied verbatim): install its
    // ImGui canvas backend and start it on this GLES3 context, exactly as
    // AKUN root main.cpp does. Dark glass colours are AKUN's
    // SyncLgxTheme dark values.
    glass_host::InstallBackend();
    if (!glass_host::Startup())
        __android_log_print(ANDROID_LOG_ERROR, kTag, "liquid glass startup failed; buttons will not draw");
    lgx::GlassColors glassColors;
    glassColors.primary = lgx::Rgba(0.08f, 0.09f, 0.12f, 1.0f);
    glassColors.secondary = lgx::Rgba(0.13f, 0.15f, 0.20f, 1.0f);
    lgx::setGlassColors(glassColors, false);
    __android_log_print(ANDROID_LOG_INFO, kTag, "ready: root SurfaceControl + OpenGL ES3 + Dear ImGui");
    return true;
}
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--selftest") == 0) {
            std::printf("starlight selftest ok\n");
            return 0;
        }
    }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGHUP, on_signal);
    setvbuf(stdout, nullptr, _IOLBF, 0);

    TouchInput touch;
    bool touchOk = touch.init();
    __android_log_print(ANDROID_LOG_INFO, kTag, "touch init=%d summary=%s", touchOk ? 1 : 0, touch.summary().c_str());
    std::fprintf(stderr, "[startup] touch init=%d panel=%s\n", touchOk ? 1 : 0, touch.summary().c_str());
    GyroInput gyro;
    gyro.init();
    VolumeKeys volKeys;
    volKeys.init();
    std::fflush(stderr);

    RootSurface surface;
    starlight::Panel panel;
    Recorder recorder;
    int recCropX = 0, recCropY = 0, recCropW = 0, recCropH = 0;
    std::vector<uint8_t> recPixels;
    auto nextRecFrame = std::chrono::steady_clock::now();
    auto stopRecording = [&]() {
        if (!recorder.active()) return;
        const std::string saved = recorder.stop();
        panel.recording = false;
        panel.recordMode = false;
        if (!saved.empty()) {
            std::snprintf(panel.recordMsg, sizeof panel.recordMsg,
                          panel.chinese ? "已保存到 Download 文件夹" : "Saved to Download");
            panel.recordMsgTimer = 4.f;
        }
    };
    bool active = false;
    bool visible = true;  // toggled by volume keys
    auto last = std::chrono::steady_clock::now();
    auto nextFrame = last;
    auto perfStart = last;
    int perfFrames = 0;
    float elapsed = 0.f;
    constexpr bool kArtFlowEnabled = false;
    float dt = 1.0f / 60.0f;
    while (running.load()) {
        auto now = std::chrono::steady_clock::now();
        dt = std::chrono::duration<float>(now - last).count();
        last = now;
        if (dt > 0.1f) dt = 0.1f;
        if (dt <= 0.f) dt = 0.016f;
        elapsed += dt;

        if (volKeys.pollToggle()) {
            visible = !visible;
            std::fprintf(stderr, "[volkey] panel %s\n", visible ? "shown" : "hidden");
            std::fflush(stderr);
            if (!visible) {
                // Clear both buffers to fully transparent, then stop drawing
                // and hand the touch panel back to the system.
                if (active && surface.display != EGL_NO_DISPLAY &&
                    surface.surface != EGL_NO_SURFACE) {
                    for (int i = 0; i < 2; ++i) {
                        glViewport(0, 0, surface.width, surface.height);
                        glClearColor(0.f, 0.f, 0.f, 0.f);
                        glClear(GL_COLOR_BUFFER_BIT);
                        eglSwapBuffers(surface.display, surface.surface);
                    }
                }
                touch.setGrabbed(false);
            } else {
                touch.drain();
                touch.setGrabbed(true);
                nextFrame = now;
            }
        }
        if (!visible) {
            // Idle while hidden: no rendering, no touch interception. Still
            // watch for rotation so the surface is rebuilt fresh on show.
            auto hiddenInfo = android::ANativeWindowCreator::GetDisplayInfo();
            if (active && hiddenInfo.width > 0 &&
                (hiddenInfo.orientation != surface.rotation ||
                 hiddenInfo.width != surface.width || hiddenInfo.height != surface.height)) {
                stopRecording();
                destroySurface(surface);
                active = false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        auto info = android::ANativeWindowCreator::GetDisplayInfo();
        if (!active) {
            if (info.width > 0 && info.height > 0) {
                active = createSurface(surface, info);
                if (!active) std::this_thread::sleep_for(std::chrono::milliseconds(500));
            } else {
                __android_log_print(ANDROID_LOG_WARN, kTag, "waiting for display info");
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                continue;
            }
            if (!active) continue;
        } else if (info.width > 0 && (info.orientation != surface.rotation ||
                    info.width != surface.width || info.height != surface.height)) {
            __android_log_print(ANDROID_LOG_INFO, kTag, "display changed; rebuilding surface");
            stopRecording();
            destroySurface(surface);
            active = false;
            continue;
        }

        if (panel.uiBounds[2] > panel.uiBounds[0] && panel.uiBounds[3] > panel.uiBounds[1])
            touch.setObstacle(panel.uiBounds[0], panel.uiBounds[1],
                              panel.uiBounds[2], panel.uiBounds[3]);
        else
            touch.setObstacle(0, 0, 0, 0);
        touch.poll(surface.width, surface.height, surface.rotation);
        const auto input = touch.sample();
        if (panel.gyroMode) {
            gyro.poll(dt);
            panel.tiltX = gyro.x;
            panel.tiltY = gyro.y;
        } else {
            // Static + draggable: ease tilt back to zero, sensor not polled.
            panel.tiltX *= 0.8f;
            panel.tiltY *= 0.8f;
            if (std::abs(panel.tiltX) < 0.001f) panel.tiltX = 0;
            if (std::abs(panel.tiltY) < 0.001f) panel.tiltY = 0;
        }
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(static_cast<float>(surface.width), static_cast<float>(surface.height));
        io.DeltaTime = dt;
        io.MousePos = ImVec2(input.x, input.y);
        io.MouseDown[0] = input.down;

        if (kArtFlowEnabled) renderFlowFrame(surface, elapsed, panel.tiltX, panel.tiltY);
        lgx::beginFrame(dt);
        ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();
        glass_host::SyncFrameState();
        const auto panelArt = kArtFlowEnabled
            ? reinterpret_cast<ImTextureID>(static_cast<intptr_t>(surface.starflow))
            : reinterpret_cast<ImTextureID>(static_cast<intptr_t>(surface.artwork));
        panel.draw(ImTextureID{}, panelArt, ImTextureID{});
        ImGui::Render();
        glViewport(0, 0, surface.width, surface.height);
        glClearColor(0.f, 0.f, 0.f, 0.f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        // Panel self-recording: read back the panel's own framebuffer
        // region (30 fps) and hand it to the encoder thread. Volume-key
        // hide pauses submission (no frames queued while hidden).
        if (panel.recordMode && !recorder.active()) {
            recCropX = std::max(0, static_cast<int>(panel.uiBounds[0]));
            recCropY = std::max(0, static_cast<int>(panel.uiBounds[1]));
            recCropW = std::min(surface.width - recCropX,
                                static_cast<int>(panel.uiBounds[2]) - recCropX) & ~1;
            recCropH = std::min(surface.height - recCropY,
                                static_cast<int>(panel.uiBounds[3]) - recCropY) & ~1;
            std::string err;
            if (recCropW >= 64 && recCropH >= 64 && recorder.start(recCropW, recCropH, err)) {
                recPixels.assign(static_cast<size_t>(recCropW) * recCropH * 4, 0);
                nextRecFrame = now;
                std::snprintf(panel.recordMsg, sizeof panel.recordMsg,
                              panel.chinese ? "开始录制" : "Recording started");
                panel.recordMsgTimer = 2.f;
            } else {
                panel.recordMode = false;
                std::snprintf(panel.recordMsg, sizeof panel.recordMsg,
                              panel.chinese ? "录制失败" : "Recording failed");
                panel.recordMsgTimer = 4.f;
                std::fprintf(stderr, "[record] start failed: %s\n", err.c_str());
            }
        } else if (!panel.recordMode && recorder.active()) {
            stopRecording();
        }
        panel.recording = recorder.active();
        panel.recordSeconds = recorder.seconds();
        if (recorder.active() && now >= nextRecFrame) {
            nextRecFrame = now + std::chrono::microseconds(33333);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(recCropX, surface.height - recCropY - recCropH,
                         recCropW, recCropH, GL_RGBA, GL_UNSIGNED_BYTE, recPixels.data());
            recorder.submit(recPixels.data(), recCropW, recCropH);
        }
        if (eglSwapBuffers(surface.display, surface.surface) != EGL_TRUE) {
            __android_log_print(ANDROID_LOG_WARN, kTag, "eglSwapBuffers failed: 0x%x", eglGetError());
        }
        if (panel.quitRequested) {
            std::fprintf(stderr, "[exit] requested from UI\n");
            std::fflush(stderr);
            break;
        }
        // High-precision 60 Hz pacing (16.667 ms deadlines, no cumulative drift).
        nextFrame += std::chrono::microseconds(16667);
        const auto postFrame = std::chrono::steady_clock::now();
        if (nextFrame > postFrame) std::this_thread::sleep_until(nextFrame);
        else nextFrame = postFrame;
        ++perfFrames;
        const auto perfNow = std::chrono::steady_clock::now();
        if (perfNow - perfStart >= std::chrono::seconds(2)) {
            const float secs = std::chrono::duration<float>(perfNow - perfStart).count();
            std::fprintf(stderr, "[perf] fps=%.1f\n", perfFrames / secs);
            std::fflush(stderr);
            perfStart = perfNow;
            perfFrames = 0;
        }
    }
    stopRecording();
    if (active) destroySurface(surface);
    touch.close();
    volKeys.close();
    gyro.close();
    __android_log_print(ANDROID_LOG_INFO, kTag, "stopped");
    return 0;
}

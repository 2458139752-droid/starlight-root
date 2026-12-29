#include "panel.h"
#include "imgui_impl_android.h"
#include "imgui_impl_opengl3.h"
#include "glass/GlassBackend.h"
#include "ytbl/GlassUI.h"
#include <android/asset_manager.h>
#include <android/log.h>
#include <android_native_app_glue.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {
constexpr const char* kTag = "StarlightNative";
struct State {
    android_app* app = nullptr;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    GLuint backdrop = 0;
    GLuint artwork = 0;
    starlight::Panel panel;
    bool ready = false;
};
State g;

void log_error(const char* message) { __android_log_print(ANDROID_LOG_ERROR, kTag, "%s", message); }

bool read_asset(const char* name, std::vector<unsigned char>& bytes) {
    if (!g.app || !g.app->activity || !g.app->activity->assetManager) return false;
    AAsset* asset = AAssetManager_open(g.app->activity->assetManager, name, AASSET_MODE_BUFFER);
    if (!asset) { __android_log_print(ANDROID_LOG_ERROR, kTag, "asset missing: %s", name); return false; }
    const off_t length = AAsset_getLength(asset);
    if (length <= 0 || length > 32 * 1024 * 1024) { AAsset_close(asset); return false; }
    bytes.resize(static_cast<size_t>(length));
    const int count = AAsset_read(asset, bytes.data(), bytes.size());
    AAsset_close(asset);
    if (count != length) { bytes.clear(); return false; }
    return true;
}

GLuint texture_from_asset(const char* name, int tw = 1120, int th = 550) {
    std::vector<unsigned char> pixels;
    if (!read_asset(name, pixels) || pixels.size() != static_cast<size_t>(tw) * th * 4u) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "invalid RGBA asset: %s", name);
        return 0;
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    const GLenum error = glGetError();
    if (error != GL_NO_ERROR) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "texture upload failed for %s: 0x%x", name, error);
        glDeleteTextures(1, &texture);
        return 0;
    }
    return texture;
}

void destroy_graphics() {
    if (g.ready) {
        glass_host::Shutdown();
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplAndroid_Shutdown();
        ImGui::DestroyContext();
        g.ready = false;
    }
    if (g.display != EGL_NO_DISPLAY) {
        eglMakeCurrent(g.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (g.backdrop) glDeleteTextures(1, &g.backdrop);
        if (g.artwork) glDeleteTextures(1, &g.artwork);
        g.backdrop = g.artwork = 0;
        if (g.context != EGL_NO_CONTEXT) eglDestroyContext(g.display, g.context);
        if (g.surface != EGL_NO_SURFACE) eglDestroySurface(g.display, g.surface);
        eglTerminate(g.display);
    }
    g.display = EGL_NO_DISPLAY;
    g.surface = EGL_NO_SURFACE;
    g.context = EGL_NO_CONTEXT;
    if (g.app && g.app->window) ANativeWindow_release(g.app->window);
}

bool init_graphics() {
    if (g.ready || !g.app || !g.app->window) return g.ready;
    ANativeWindow_acquire(g.app->window);
    g.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint major = 0, minor = 0;
    if (g.display == EGL_NO_DISPLAY || eglInitialize(g.display, &major, &minor) != EGL_TRUE) {
        log_error("EGL display initialization failed"); destroy_graphics(); return false;
    }
    const EGLint config_attrs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig config = nullptr;
    EGLint count = 0;
    if (eglChooseConfig(g.display, config_attrs, &config, 1, &count) != EGL_TRUE || count < 1) {
        log_error("no EGL ES3 window config"); destroy_graphics(); return false;
    }
    EGLint visual = 0;
    eglGetConfigAttrib(g.display, config, EGL_NATIVE_VISUAL_ID, &visual);
    ANativeWindow_setBuffersGeometry(g.app->window, 0, 0, visual);
    const EGLint context_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    g.context = eglCreateContext(g.display, config, EGL_NO_CONTEXT, context_attrs);
    g.surface = eglCreateWindowSurface(g.display, config, g.app->window, nullptr);
    if (g.context == EGL_NO_CONTEXT || g.surface == EGL_NO_SURFACE ||
        eglMakeCurrent(g.display, g.surface, g.surface, g.context) != EGL_TRUE) {
        log_error("EGL ES3 context/surface creation failed"); destroy_graphics(); return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // This demo does not write app or user settings files.
    io.LogFilename = nullptr;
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
    style.Colors[ImGuiCol_FrameBg] = ImVec4(.04f, .12f, .25f, .65f);
    ImFontConfig font_cfg;
    font_cfg.SizePixels = 15.0f;
    std::vector<unsigned char> font;
    if (read_asset("Serif.ttf", font)) {
        const size_t length = font.size();
        void* owned = IM_ALLOC(length);
        if (owned) {
            std::memcpy(owned, font.data(), length);
            font_cfg.FontDataOwnedByAtlas = true;
            if (!io.Fonts->AddFontFromMemoryTTF(owned, static_cast<int>(length), 15.0f, &font_cfg)) {
                IM_FREE(owned);
                io.Fonts->AddFontDefault();
            }
        } else io.Fonts->AddFontDefault();
    } else io.Fonts->AddFontDefault();
    std::vector<unsigned char> cjk;
    if (read_asset("CJK.ttf", cjk)) {
        const size_t cjkLength = cjk.size();
        void* cjkOwned = IM_ALLOC(cjkLength);
        if (cjkOwned) {
            std::memcpy(cjkOwned, cjk.data(), cjkLength);
            ImFontConfig mergeCfg;
            mergeCfg.MergeMode = true;
            mergeCfg.SizePixels = 15.0f;
            mergeCfg.FontDataOwnedByAtlas = true;
            if (!io.Fonts->AddFontFromMemoryTTF(cjkOwned, static_cast<int>(cjkLength), 15.0f, &mergeCfg,
                                                io.Fonts->GetGlyphRangesChineseSimplifiedCommon()))
                IM_FREE(cjkOwned);
        }
    }

    ImGui_ImplAndroid_Init(g.app->window);
    if (!ImGui_ImplOpenGL3_Init("#version 300 es")) {
        log_error("Dear ImGui OpenGL ES backend initialization failed");
        ImGui_ImplAndroid_Shutdown(); ImGui::DestroyContext(); destroy_graphics(); return false;
    }
    glass_host::InstallBackend();
    if (!glass_host::Startup())
        log_error("liquid glass startup failed; buttons will not draw");
    lgx::GlassColors glassColors;
    glassColors.primary = lgx::Rgba(0.08f, 0.09f, 0.12f, 1.0f);
    glassColors.secondary = lgx::Rgba(0.13f, 0.15f, 0.20f, 1.0f);
    lgx::setGlassColors(glassColors, false);
    g.backdrop = texture_from_asset("backdrop.rgba");
    g.artwork = texture_from_asset("panel.rgba", 2240, 1100);
    if (!g.backdrop || !g.artwork) {
        log_error("art texture initialization failed"); destroy_graphics(); return false;
    }
    g.ready = true;
    __android_log_print(ANDROID_LOG_INFO, kTag, "Ready: NativeActivity + Dear ImGui + OpenGL ES 3");
    return true;
}

void on_command(android_app*, int32_t command) {
    if (command == APP_CMD_INIT_WINDOW) init_graphics();
    else if (command == APP_CMD_TERM_WINDOW) destroy_graphics();
    else if (command == APP_CMD_LOST_FOCUS && g.ready) g.panel.quiet = true;
    else if (command == APP_CMD_GAINED_FOCUS && g.ready) g.panel.quiet = false;
}

int32_t on_input(android_app*, AInputEvent* event) {
    return ImGui_ImplAndroid_HandleInputEvent(event);
}

void frame() {
    if (!g.ready || g.display == EGL_NO_DISPLAY || g.surface == EGL_NO_SURFACE) return;
    lgx::beginFrame(ImGui::GetIO().DeltaTime);
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplAndroid_NewFrame();
    ImGui::NewFrame();
    glass_host::SyncFrameState();
    g.panel.draw(reinterpret_cast<ImTextureID>(static_cast<intptr_t>(g.backdrop)),
                 reinterpret_cast<ImTextureID>(static_cast<intptr_t>(g.artwork)));
    if (g.panel.quitRequested && g.app && g.app->activity) {
        ANativeActivity_finish(g.app->activity);
        g.panel.quitRequested = false;
    }
    ImGui::Render();
    ImGuiIO& io = ImGui::GetIO();
    glViewport(0, 0, static_cast<GLsizei>(io.DisplaySize.x), static_cast<GLsizei>(io.DisplaySize.y));
    glClearColor(.012f, .025f, .050f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    if (eglSwapBuffers(g.display, g.surface) != EGL_TRUE) {
        const EGLint error = eglGetError();
        __android_log_print(ANDROID_LOG_WARN, kTag, "eglSwapBuffers: 0x%x", error);
        if (error == EGL_CONTEXT_LOST) destroy_graphics();
    }
}
}

void android_main(android_app* app) {
    app_dummy();
    g.app = app;
    app->onAppCmd = on_command;
    app->onInputEvent = on_input;
    while (true) {
        int events = 0;
        android_poll_source* source = nullptr;
        const int timeout = g.ready ? 0 : -1;
        while (ALooper_pollAll(timeout, nullptr, &events, reinterpret_cast<void**>(&source)) >= 0) {
            if (source) source->process(app, source);
            if (app->destroyRequested) { destroy_graphics(); return; }
        }
        if (app->destroyRequested) { destroy_graphics(); return; }
        frame();
    }
}

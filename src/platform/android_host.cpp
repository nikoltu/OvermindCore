#include "omc/platform/app_host.hpp"

#include <android/input.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>
#include <jni.h>
#include <poll.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <thread>

namespace omc::platform {

namespace {

android_app* g_app = nullptr;
ANativeWindow* g_window = nullptr;
std::atomic<bool> g_paused{true};
bool g_quit = false;
std::function<void()> g_surface_lost;
TouchGestures g_gestures;
std::vector<HostKey> g_keys;
double g_event_now_ms = 0;

double mono_ms() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return double(ts.tv_sec) * 1000.0 + double(ts.tv_nsec) / 1e6;
}

void on_cmd(android_app* app, int32_t cmd) {
    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            g_window = app->window;
            if (g_window) g_gestures.set_view(float(ANativeWindow_getWidth(g_window)), float(ANativeWindow_getHeight(g_window)));
            break;
        case APP_CMD_TERM_WINDOW:
            if (g_surface_lost) g_surface_lost();
            g_window = nullptr;
            break;
        case APP_CMD_RESUME: g_paused = false; break;
        case APP_CMD_PAUSE: g_paused = true; break;
        case APP_CMD_DESTROY: g_quit = true; break;
        default: break;
    }
}

PointerAction to_action(int32_t masked) {
    switch (masked) {
        case AMOTION_EVENT_ACTION_DOWN:
        case AMOTION_EVENT_ACTION_POINTER_DOWN: return PointerAction::Down;
        case AMOTION_EVENT_ACTION_UP:
        case AMOTION_EVENT_ACTION_POINTER_UP: return PointerAction::Up;
        case AMOTION_EVENT_ACTION_CANCEL: return PointerAction::Cancel;
        case AMOTION_EVENT_ACTION_HOVER_ENTER:
        case AMOTION_EVENT_ACTION_HOVER_MOVE: return PointerAction::HoverMove;
        case AMOTION_EVENT_ACTION_HOVER_EXIT: return PointerAction::HoverExit;
        default: return PointerAction::Move;
    }
}

PointerEvent pointer_at(AInputEvent* e, size_t i, PointerAction a) {
    PointerEvent p;
    p.action = a;
    p.id = AMotionEvent_getPointerId(e, i);
    p.x = AMotionEvent_getX(e, i);
    p.y = AMotionEvent_getY(e, i);
    p.contact_major = AMotionEvent_getTouchMajor(e, i);
    const int32_t tool = AMotionEvent_getToolType(e, i);
    p.tool = (tool == AMOTION_EVENT_TOOL_TYPE_STYLUS || tool == AMOTION_EVENT_TOOL_TYPE_ERASER) ? PointerTool::Pen : PointerTool::Finger;
    p.pen_button = (AMotionEvent_getButtonState(e) & (AMOTION_EVENT_BUTTON_STYLUS_PRIMARY | AMOTION_EVENT_BUTTON_SECONDARY)) != 0;
    return p;
}

int32_t on_input(android_app*, AInputEvent* e) {
    if (AInputEvent_getType(e) == AINPUT_EVENT_TYPE_KEY) {
        const int32_t action = AKeyEvent_getAction(e);
        if (action != AKEY_EVENT_ACTION_DOWN && action != AKEY_EVENT_ACTION_UP) return 0;
        const int32_t meta = AKeyEvent_getMetaState(e);
        HostKey k;
        k.code = AKeyEvent_getKeyCode(e);
        k.down = action == AKEY_EVENT_ACTION_DOWN;
        k.repeat = AKeyEvent_getRepeatCount(e) > 0;
        k.shift = (meta & AMETA_SHIFT_ON) != 0;
        k.ctrl = (meta & AMETA_CTRL_ON) != 0;
        k.alt = (meta & AMETA_ALT_ON) != 0;
        if (k.code == AKEYCODE_VOLUME_UP || k.code == AKEYCODE_VOLUME_DOWN) return 0;
        g_keys.push_back(k);
        return 1;
    }
    if (AInputEvent_getType(e) != AINPUT_EVENT_TYPE_MOTION) return 0;
    const int32_t raw = AMotionEvent_getAction(e);
    const int32_t masked = raw & AMOTION_EVENT_ACTION_MASK;
    const size_t idx = size_t((raw & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
    const double now = mono_ms();
    g_event_now_ms = now;
    const PointerAction action = to_action(masked);
    if (action == PointerAction::Move || action == PointerAction::Cancel) {
        for (size_t i = 0; i < AMotionEvent_getPointerCount(e); ++i) g_gestures.feed(pointer_at(e, i, action), now);
    } else {
        g_gestures.feed(pointer_at(e, idx, action), now);
    }
    return 1;
}

JNIEnv* jni() {
    JNIEnv* env = nullptr;
    g_app->activity->vm->AttachCurrentThread(&env, nullptr);
    return env;
}

std::string to_string(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string out = c ? c : "";
    if (c) env->ReleaseStringUTFChars(s, c);
    env->DeleteLocalRef(s);
    return out;
}

std::string call_string(const char* method) {
    JNIEnv* env = jni();
    jclass cls = env->GetObjectClass(g_app->activity->clazz);
    jmethodID m = env->GetMethodID(cls, method, "()Ljava/lang/String;");
    std::string out = to_string(env, static_cast<jstring>(env->CallObjectMethod(g_app->activity->clazz, m)));
    env->DeleteLocalRef(cls);
    return out;
}

void log_pipe() {
    int fds[2];
    if (pipe(fds) != 0) return;
    dup2(fds[1], 1);
    dup2(fds[1], 2);
    setvbuf(stdout, nullptr, _IOLBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    std::thread([fd = fds[0]] {
        char buf[1024];
        ssize_t n;
        while ((n = read(fd, buf, sizeof buf - 1)) > 0) {
            if (buf[n - 1] == '\n') --n;
            buf[n] = 0;
            __android_log_write(ANDROID_LOG_INFO, "overmindcore", buf);
        }
    }).detach();
}

}

void host_attach(android_app* app) {
    g_app = app;
    app->onAppCmd = on_cmd;
    app->onInputEvent = on_input;
    log_pipe();
}

void* host_window() { return g_window; }

void host_window_size(int& w, int& h) {
    w = g_window ? ANativeWindow_getWidth(g_window) : 0;
    h = g_window ? ANativeWindow_getHeight(g_window) : 0;
}

void host_pump(int timeout_ms) {
    int events = 0;
    android_poll_source* source = nullptr;
    int timeout = timeout_ms;
    while (ALooper_pollOnce(timeout, nullptr, &events, reinterpret_cast<void**>(&source)) >= 0) {
        if (source) source->process(g_app, source);
        if (g_app->destroyRequested) g_quit = true;
        timeout = 0;
    }
}

bool host_wait_for_surface() {
    while (!g_quit && !g_window) host_pump(50);
    return g_window != nullptr;
}

bool host_quit_requested() { return g_quit; }
bool host_paused() { return g_paused.load(); }
void host_on_surface_lost(std::function<void()> fn) { g_surface_lost = std::move(fn); }

TouchFrame host_touch_frame(double now_ms) {
    if (g_window) g_gestures.set_view(float(ANativeWindow_getWidth(g_window)), float(ANativeWindow_getHeight(g_window)));
    return g_gestures.next_frame(now_ms);
}

std::vector<HostKey> host_take_keys() {
    std::vector<HostKey> out;
    out.swap(g_keys);
    return out;
}

std::string host_internal_dir() { return g_app->activity->internalDataPath ? g_app->activity->internalDataPath : ""; }
std::string host_external_dir() { return g_app->activity->externalDataPath ? g_app->activity->externalDataPath : host_internal_dir(); }
std::string host_launch_args() { return call_string("launchArgs"); }
std::string host_clipboard() { return call_string("clipboardText"); }

int host_dialog(const std::string& title, const std::string& message, const std::string& yes, const std::string& no) {
    JNIEnv* env = jni();
    jobject act = g_app->activity->clazz;
    jclass cls = env->GetObjectClass(act);
    jmethodID start = env->GetMethodID(cls, "startDialog", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");
    jmethodID poll_m = env->GetMethodID(cls, "pollDialog", "()I");
    jstring jt = env->NewStringUTF(title.c_str());
    jstring jm = env->NewStringUTF(message.c_str());
    jstring jy = env->NewStringUTF(yes.c_str());
    jstring jn = no.empty() ? nullptr : env->NewStringUTF(no.c_str());
    env->CallVoidMethod(act, start, jt, jm, jy, jn);
    int result = -1;
    while (result < 0 && !g_quit) {
        host_pump(50);
        result = env->CallIntMethod(act, poll_m);
    }
    env->DeleteLocalRef(jt);
    env->DeleteLocalRef(jm);
    env->DeleteLocalRef(jy);
    if (jn) env->DeleteLocalRef(jn);
    env->DeleteLocalRef(cls);
    return result < 0 ? 0 : result;
}

void host_detach_thread() {
    if (g_app) g_app->activity->vm->DetachCurrentThread();
}

}

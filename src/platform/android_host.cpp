#include "omc/platform/app_host.hpp"
#include "omc/platform/screen_size.hpp"
#include "omc/platform/text_input.hpp"
#include "omc/platform/touch_input.hpp"

#include <android/configuration.h>
#include <android/input.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>
#include <dlfcn.h>
#include <jni.h>
#include <malloc.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace omc::platform {

const ControlMode kDefaultControlMode = ControlMode::Touch;

namespace {

android_app* g_app = nullptr;
ANativeWindow* g_window = nullptr;
std::atomic<bool> g_paused{true};
bool g_quit = false;
std::function<void()> g_surface_lost;
std::function<void()> g_background;
TouchGestures g_gestures;
bool g_touch_on = false;
std::atomic<bool> g_typing{false};
float g_px_per_mm = 0;
TouchLayout g_layout = TouchLayout::DoubleTap;
constexpr int32_t kToolPalm = 5;
constexpr int32_t kFlagCanceled = 0x20;
constexpr int32_t kPenButtonDown = 211, kPenButtonUp = 212, kPenButtonMove = 213, kPenButtonCancel = 214;
std::vector<HostKey> g_keys;
std::vector<int> g_held;
int g_multicast = 0;
double g_event_now_ms = 0;

double mono_ms() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return double(ts.tv_sec) * 1000.0 + double(ts.tv_nsec) / 1e6;
}

float px_per_mm() {
    const int32_t dpi = g_app && g_app->config ? AConfiguration_getDensity(g_app->config) : 0;
    const bool known = dpi > 0 && dpi < ACONFIGURATION_DENSITY_ANY;
    return float(known ? dpi : ACONFIGURATION_DENSITY_MEDIUM) / 25.4f;
}

JNIEnv* jni() {
    JNIEnv* env = nullptr;
    g_app->activity->vm->AttachCurrentThread(&env, nullptr);
    return env;
}

struct TouchDevice {
    bool pen = false;
    float contact_max = 0;
};

TouchDevice touch_device() {
    TouchDevice out;
    if (!g_app) return out;
    JNIEnv* env = jni();
    if (!env || env->PushLocalFrame(16) != 0) return out;
    jclass cls = env->FindClass("android/view/InputDevice");
    jclass range_cls = env->FindClass("android/view/InputDevice$MotionRange");
    jmethodID ids_m = cls ? env->GetStaticMethodID(cls, "getDeviceIds", "()[I") : nullptr;
    jmethodID get_m = ids_m ? env->GetStaticMethodID(cls, "getDevice", "(I)Landroid/view/InputDevice;") : nullptr;
    jmethodID src_m = get_m ? env->GetMethodID(cls, "getSources", "()I") : nullptr;
    jmethodID range_m = src_m ? env->GetMethodID(cls, "getMotionRange", "(II)Landroid/view/InputDevice$MotionRange;") : nullptr;
    jmethodID max_m = range_m && range_cls ? env->GetMethodID(range_cls, "getMax", "()F") : nullptr;
    jintArray ids = max_m ? static_cast<jintArray>(env->CallStaticObjectMethod(cls, ids_m)) : nullptr;
    const jsize n = ids && !env->ExceptionCheck() ? env->GetArrayLength(ids) : 0;
    for (jsize i = 0; i < n && !env->ExceptionCheck(); ++i) {
        jint id = 0;
        env->GetIntArrayRegion(ids, i, 1, &id);
        jobject dev = env->CallStaticObjectMethod(cls, get_m, id);
        if (env->ExceptionCheck() || !dev) continue;
        const jint sources = env->CallIntMethod(dev, src_m);
        if ((sources & AINPUT_SOURCE_STYLUS) == AINPUT_SOURCE_STYLUS) out.pen = true;
        if ((sources & AINPUT_SOURCE_TOUCHSCREEN) == AINPUT_SOURCE_TOUCHSCREEN) {
            jobject range = env->CallObjectMethod(dev, range_m, jint(AMOTION_EVENT_AXIS_TOUCH_MAJOR), jint(AINPUT_SOURCE_TOUCHSCREEN));
            if (!env->ExceptionCheck() && range) out.contact_max = std::max(out.contact_max, float(env->CallFloatMethod(range, max_m)));
            if (range) env->DeleteLocalRef(range);
        }
        env->DeleteLocalRef(dev);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->PopLocalFrame(nullptr);
    return out;
}

void sync_touch_mode(double now) {
    const bool on = touch_mode_on();
    const float density = on ? px_per_mm() : 0.0f;
    const TouchLayout layout = touch_layout();
    if (on == g_touch_on && density == g_px_per_mm && layout == g_layout) return;
    g_touch_on = on;
    g_px_per_mm = density;
    g_layout = layout;
    TouchConfig cfg;
    if (on) {
        cfg = TouchConfig::for_density(density, touch_limits(layout));
        const TouchDevice device = touch_device();
        cfg.has_pen = device.pen;
        int w = 0, h = 0;
        host_window_size(w, h);
        cfg.contact_scale = touch_contact_scale(device.contact_max, float(w), float(h));
    }
    g_gestures.set_config(cfg, now);
}

void release_input() {
    static const bool old = std::getenv("OMC_FOCUS_RELEASE_OLD") != nullptr;
    if (g_touch_on) g_gestures.cancel_all(mono_ms());
    if (old) return;
    if (!g_touch_on) g_gestures.set_config(TouchConfig{}, mono_ms());
    for (const int code : g_held) {
        HostKey k;
        k.code = code;
        g_keys.push_back(k);
    }
    g_held.clear();
}

void measure_screen() {
    if (!g_window) return;
    static const bool old = std::getenv("OMC_SCREEN_DPI_OLD") != nullptr;
    const float nominal = px_per_mm() * 25.4f, height = float(ANativeWindow_getHeight(g_window));
    float dpi = nominal;
    set_screen_height_mm(height / nominal * 25.4f);
    JNIEnv* env = old ? nullptr : jni();
    if (!env || env->PushLocalFrame(8) != 0) return;
    jobject act = g_app->activity->clazz;
    jmethodID res_m = env->GetMethodID(env->GetObjectClass(act), "getResources", "()Landroid/content/res/Resources;");
    jobject res = res_m ? env->CallObjectMethod(act, res_m) : nullptr;
    jmethodID dm_m = res ? env->GetMethodID(env->GetObjectClass(res), "getDisplayMetrics", "()Landroid/util/DisplayMetrics;") : nullptr;
    jobject dm = dm_m ? env->CallObjectMethod(res, dm_m) : nullptr;
    if (dm) {
        jclass cls = env->GetObjectClass(dm);
        const float x = env->GetFloatField(dm, env->GetFieldID(cls, "xdpi", "F"));
        const float y = env->GetFloatField(dm, env->GetFieldID(cls, "ydpi", "F"));
        dpi = std::max(screen_dpi(x, nominal), screen_dpi(y, nominal));
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->PopLocalFrame(nullptr);
    set_screen_height_mm(height / dpi * 25.4f);
}

void on_cmd(android_app* app, int32_t cmd) {
    switch (cmd) {
        case APP_CMD_WINDOW_RESIZED:
        case APP_CMD_CONFIG_CHANGED: measure_screen(); break;
        case APP_CMD_INIT_WINDOW:
            g_window = app->window;
            if (g_window) g_gestures.set_view(float(ANativeWindow_getWidth(g_window)), float(ANativeWindow_getHeight(g_window)));
            measure_screen();
            break;
        case APP_CMD_TERM_WINDOW:
            if (g_surface_lost) g_surface_lost();
            g_window = nullptr;
            break;
        case APP_CMD_RESUME: g_paused = false; break;
        case APP_CMD_PAUSE:
            g_paused = true;
            release_input();
            if (g_background) g_background();
            break;
        case APP_CMD_LOST_FOCUS: release_input(); break;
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
    p.pressure = AMotionEvent_getPressure(e, i);
    if (g_touch_on && tool == kToolPalm) p.tool = PointerTool::Palm;
    p.pen_button = (AMotionEvent_getButtonState(e) & (AMOTION_EVENT_BUTTON_STYLUS_PRIMARY | AMOTION_EVENT_BUTTON_SECONDARY)) != 0;
    return p;
}

int32_t plain_pen_action(int32_t masked) {
    switch (masked) {
        case kPenButtonDown: return AMOTION_EVENT_ACTION_DOWN;
        case kPenButtonUp: return AMOTION_EVENT_ACTION_UP;
        case kPenButtonMove: return AMOTION_EVENT_ACTION_MOVE;
        case kPenButtonCancel: return AMOTION_EVENT_ACTION_CANCEL;
        default: return masked;
    }
}

void feed_touch_mode(AInputEvent* e, int32_t masked, size_t idx) {
    const double at = double(AMotionEvent_getEventTime(e)) / 1e6;
    const int32_t plain = plain_pen_action(masked);
    PointerAction action = to_action(plain);
    if (action == PointerAction::Up && (AMotionEvent_getFlags(e) & kFlagCanceled)) action = PointerAction::Cancel;
    const bool every = plain == AMOTION_EVENT_ACTION_MOVE || plain == AMOTION_EVENT_ACTION_CANCEL;
    if (!every && action == PointerAction::Move) return;
    const size_t from = every ? 0 : idx, to = every ? AMotionEvent_getPointerCount(e) : idx + 1;
    for (size_t i = from; i < to; ++i) {
        PointerEvent p = pointer_at(e, i, action);
        p.first = plain == AMOTION_EVENT_ACTION_DOWN;
        if (plain != masked) p.pen_button = true;
        g_gestures.feed(p, at);
    }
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
        g_held.erase(std::remove(g_held.begin(), g_held.end(), k.code), g_held.end());
        if (k.down) g_held.push_back(k.code);
        g_keys.push_back(k);
        return 1;
    }
    if (AInputEvent_getType(e) != AINPUT_EVENT_TYPE_MOTION) return 0;
    const int32_t raw = AMotionEvent_getAction(e);
    const int32_t masked = raw & AMOTION_EVENT_ACTION_MASK;
    const size_t idx = size_t((raw & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
    if (g_touch_on) {
        feed_touch_mode(e, masked, idx);
        return 1;
    }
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

std::string to_string(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string out = c ? c : "";
    if (c) env->ReleaseStringUTFChars(s, c);
    env->DeleteLocalRef(s);
    return out;
}

void call_void(const char* method) {
    JNIEnv* env = jni();
    jclass cls = env->GetObjectClass(g_app->activity->clazz);
    env->CallVoidMethod(g_app->activity->clazz, env->GetMethodID(cls, method, "()V"));
    env->DeleteLocalRef(cls);
}

std::string call_string(const char* method) {
    JNIEnv* env = jni();
    jclass cls = env->GetObjectClass(g_app->activity->clazz);
    jmethodID m = env->GetMethodID(cls, method, "()Ljava/lang/String;");
    std::string out = to_string(env, static_cast<jstring>(env->CallObjectMethod(g_app->activity->clazz, m)));
    env->DeleteLocalRef(cls);
    return out;
}

int call_int(const char* method, int unknown) {
    if (!g_app) return unknown;
    JNIEnv* env = jni();
    if (!env) return unknown;
    jclass cls = env->GetObjectClass(g_app->activity->clazz);
    jmethodID m = env->GetMethodID(cls, method, "()I");
    int out = m ? int(env->CallIntMethod(g_app->activity->clazz, m)) : unknown;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        out = unknown;
    }
    env->DeleteLocalRef(cls);
    return out;
}

void log_pipe() {
    static bool open = false;
    if (open) return;
    int fds[2];
    if (pipe(fds) != 0) return;
    open = true;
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
    g_window = nullptr;
    g_paused = true;
    g_quit = false;
    g_surface_lost = nullptr;
    g_background = nullptr;
    g_gestures = TouchGestures();
    g_touch_on = false;
    g_px_per_mm = 0;
    g_keys.clear();
    g_held.clear();
    g_multicast = 0;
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
void host_on_background(std::function<void()> fn) { g_background = std::move(fn); }

void read_screen_cover(double now_ms) {
    static double at = -1.0e9;
    static bool typing = false;
    if (now_ms - at < (typing ? 50.0 : 500.0) || !g_window) return;
    at = now_ms;
    const float w = float(ANativeWindow_getWidth(g_window)), h = float(ANativeWindow_getHeight(g_window));
    if (w <= 0.0f || h <= 0.0f) return;
    const HostInsets in = host_safe_insets();
    set_screen_cover({float(in.left) / w, float(in.top) / h, float(in.right) / w, float(in.bottom) / h});
    set_screen_corner(float(in.corner) / h);
    typing = g_typing.load();
    set_screen_keyboard(typing ? float(call_int("keyboardHeight", 0)) / h : 0.0f);
}

TouchFrame host_touch_frame(double now_ms) {
    read_screen_cover(now_ms);
    if (g_window) g_gestures.set_view(float(ANativeWindow_getWidth(g_window)), float(ANativeWindow_getHeight(g_window)));
    sync_touch_mode(now_ms);
    const TouchFrame frame = g_gestures.next_frame(now_ms);
    if (g_touch_on) {
        TouchBatch batch;
        batch.gestures = g_gestures.take_gestures();
        batch.raw = g_gestures.take_raw();
        int w = 0, h = 0;
        host_window_size(w, h);
        batch.view_w = float(w);
        batch.view_h = float(h);
        batch.px_per_dp = g_px_per_mm * kDpMm;
        batch.now_ms = now_ms;
        batch.pen = g_gestures.pen_last();
        publish_touch(std::move(batch));
    }
    return frame;
}

std::vector<HostKey> host_take_keys() {
    std::vector<HostKey> out;
    out.swap(g_keys);
    return out;
}

std::string host_internal_dir() { return g_app->activity->internalDataPath ? g_app->activity->internalDataPath : ""; }
std::string host_external_dir() { return g_app->activity->externalDataPath ? g_app->activity->externalDataPath : host_internal_dir(); }
std::string host_launch_args() { return call_string("launchArgs"); }
void text_input_show() {
    g_typing = true;
    call_void("showTextInput");
}
void text_input_hide() {
    g_typing = false;
    call_void("hideTextInput");
}
std::string text_input_take() { return call_string("takeTypedText"); }
std::string host_clipboard() { return call_string("clipboardText"); }
std::string host_data_folder() { return call_string("dataFolder"); }

void host_loading(int percent) {
    JNIEnv* env = jni();
    jobject act = g_app->activity->clazz;
    jclass cls = env->GetObjectClass(act);
    jmethodID m = env->GetMethodID(cls, "setLoading", "(I)V");
    env->CallVoidMethod(act, m, jint(percent));
    env->DeleteLocalRef(cls);
}

void host_loading_layer(int id, int x, int y, int w, int h, int view_w, int view_h, const unsigned char* rgba) {
    JNIEnv* env = g_app ? jni() : nullptr;
    if (!env) return;
    jobject act = g_app->activity->clazz;
    jclass cls = env->GetObjectClass(act);
    jmethodID m = env->GetMethodID(cls, "loadingLayer", "(IIIIIIILjava/nio/ByteBuffer;)V");
    jobject px = m ? env->NewDirectByteBuffer(const_cast<unsigned char*>(rgba), jlong(w) * h * 4) : nullptr;
    if (px) env->CallVoidMethod(act, m, jint(id), jint(x), jint(y), jint(w), jint(h), jint(view_w), jint(view_h), px);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (px) env->DeleteLocalRef(px);
    env->DeleteLocalRef(cls);
}

HostInsets host_safe_insets() {
    HostInsets out;
    JNIEnv* env = g_app ? jni() : nullptr;
    if (!env) return out;
    jclass cls = env->GetObjectClass(g_app->activity->clazz);
    jmethodID m = env->GetMethodID(cls, "safeInsets", "()[I");
    jintArray a = m ? static_cast<jintArray>(env->CallObjectMethod(g_app->activity->clazz, m)) : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    } else if (a) {
        jint v[5] = {0, 0, 0, 0, 0};
        if (env->GetArrayLength(a) == 5) env->GetIntArrayRegion(a, 0, 5, v);
        out = HostInsets{int(v[0]), int(v[1]), int(v[2]), int(v[3]), int(v[4])};
        env->DeleteLocalRef(a);
    }
    env->DeleteLocalRef(cls);
    return out;
}

float host_px_per_dp() { return px_per_mm() * kDpMm; }

bool host_battery_celsius(double& celsius) {
    const int tenths = call_int("batteryTenths", INT_MIN);
    if (tenths == INT_MIN) return false;
    celsius = double(tenths) / 10.0;
    return true;
}

namespace {

struct WorkHint {
    using Manager = void* (*)();
    using Create = void* (*)(void*, const std::int32_t*, std::size_t, std::int64_t);
    using Report = int (*)(void*, std::int64_t);
    void* session = nullptr;
    Report report = nullptr;

    WorkHint() {
        if (std::getenv("OMC_NO_WORK_HINT")) return;
        void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
        if (!lib) return;
        const auto manager = reinterpret_cast<Manager>(dlsym(lib, "APerformanceHint_getManager"));
        const auto create = reinterpret_cast<Create>(dlsym(lib, "APerformanceHint_createSession"));
        report = reinterpret_cast<Report>(dlsym(lib, "APerformanceHint_reportActualWorkDuration"));
        void* m = manager && create && report ? manager() : nullptr;
        const std::int32_t tid = gettid();
        if (m) session = create(m, &tid, 1, kTargetNs);
        __android_log_print(ANDROID_LOG_INFO, "overmindcore", "work hint %s", session ? "on" : "not available");
    }

    static constexpr std::int64_t kTargetNs = 12000000;
};

}

void host_frame_work(double work_ms) {
    static WorkHint hint;
    if (hint.session && work_ms > 0.0) hint.report(hint.session, std::int64_t(work_ms * 1e6));
}

int host_thermal_status() { return call_int("thermalStatus", -1); }

double host_native_heap_mb() { return double(std::size_t(mallinfo().uordblks)) / 1048576.0; }

bool host_mobile() { return true; }

bool host_debuggable() { return call_int("debuggable", 0) == 1; }

bool host_open_importer(const std::string& reason) {
    JNIEnv* env = jni();
    jobject act = g_app->activity->clazz;
    jclass cls = env->GetObjectClass(act);
    jmethodID m = env->GetMethodID(cls, "openImporter", "(Ljava/lang/String;)V");
    jstring jr = env->NewStringUTF(reason.c_str());
    env->CallVoidMethod(act, m, jr);
    env->DeleteLocalRef(jr);
    env->DeleteLocalRef(cls);
    return true;
}

void host_multicast(bool on) {
    const int before = g_multicast;
    g_multicast = std::max(0, before + (on ? 1 : -1));
    if (!g_app || (before > 0) == (g_multicast > 0)) return;
    JNIEnv* env = jni();
    jclass cls = env->GetObjectClass(g_app->activity->clazz);
    jmethodID m = env->GetMethodID(cls, "setMulticast", "(Z)V");
    env->CallVoidMethod(g_app->activity->clazz, m, jboolean(on));
    env->DeleteLocalRef(cls);
}

int host_dialog(const std::string& title, const std::string& message, const std::string& yes, const std::string& no) {
    if (g_quit) return 0;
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

void host_detach_worker() {
    if (g_app) g_app->activity->vm->DetachCurrentThread();
}

void host_detach_thread() {
    if (g_app) g_app->activity->vm->DetachCurrentThread();
    g_app = nullptr;
}

}

#include "touch_input.h"

#include <android/log.h>
#include <dirent.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace {
constexpr const char* kTag = "StarlightRoot";
bool bitSet(const unsigned long* bits, int n) {
    return (bits[n / (8 * sizeof(unsigned long))] >> (n % (8 * sizeof(unsigned long)))) & 1UL;
}
}

bool TouchInput::init() {
    close();
    DIR* dir = opendir("/dev/input");
    if (!dir) {
        std::fprintf(stderr, "[touch] open /dev/input failed: %s\n", strerror(errno));
        return false;
    }
    std::vector<std::string> paths;
    while (dirent* entry = readdir(dir)) {
        if (strncmp(entry->d_name, "event", 5) == 0) paths.emplace_back("/dev/input/") += entry->d_name;
    }
    closedir(dir);
    for (const std::string& path : paths) {
        int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned long absBits[8]{};
        if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absBits)), absBits) < 0 ||
            !bitSet(absBits, ABS_MT_POSITION_X) || !bitSet(absBits, ABS_MT_POSITION_Y)) {
            ::close(fd);
            continue;
        }
        input_absinfo xi{}, yi{};
        if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &xi) < 0 ||
            ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &yi) < 0 || xi.maximum <= 0 || yi.maximum <= 0) {
            ::close(fd);
            continue;
        }
        Device d;
        d.fd = fd;
        d.maxX = xi.maximum;
        d.maxY = yi.maximum;
        if (ioctl(fd, EVIOCGRAB, 1) == 0) d.grabbed = true;
        else std::fprintf(stderr, "[touch] EVIOCGRAB %s failed: %s\n", path.c_str(), strerror(errno));
        char name[128]{};
        ioctl(fd, EVIOCGNAME(sizeof(name)), name);
        std::fprintf(stderr, "[touch] %s name=%s max=%dx%d grabbed=%d\n", path.c_str(), name, d.maxX, d.maxY, d.grabbed ? 1 : 0);
        std::ostringstream ss;
        ss << path << " (" << name << ") " << d.maxX << "x" << d.maxY;
        summary_ = ss.str();
        devices_.push_back(d);
    }
    if (devices_.empty()) {
        std::fprintf(stderr, "[touch] no multi-touch panel found under /dev/input\n");
        return false;
    }
    if (!setupUinput(devices_.front())) {
        std::fprintf(stderr, "[touch] uinput passthrough unavailable; releasing grab so the system still receives all touches\n");
        for (Device& d : devices_) {
            if (d.grabbed) {
                ioctl(d.fd, EVIOCGRAB, 0);
                d.grabbed = false;
            }
        }
    } else {
        std::fprintf(stderr, "[touch] uinput passthrough ready\n");
        grabWanted_ = true;
    }
    return true;
}

void TouchInput::setGrabbed(bool grabbed) {
    if (!grabbed) {
        // End any in-flight passthrough touch so the lower app doesn't see a
        // stuck finger, then hand the panel back to the system.
        if (uinputFd_ >= 0 && passActiveLast_) {
            input_event release[] = {
                input_event{{}, EV_SYN, SYN_MT_REPORT, 0},
                input_event{{}, EV_KEY, BTN_TOUCH, 0},
                input_event{{}, EV_KEY, BTN_TOOL_FINGER, 0},
                input_event{{}, EV_SYN, SYN_REPORT, 0},
            };
            emitUinput(release, sizeof(release) / sizeof(release[0]));
            passActiveLast_ = false;
        }
        for (Device& d : devices_) {
            if (d.grabbed) {
                ioctl(d.fd, EVIOCGRAB, 0);
                d.grabbed = false;
            }
            d.slots = {};
            d.currentSlot = 0;
        }
        sample_ = Sample{};
    } else if (grabWanted_) {
        for (Device& d : devices_) {
            if (!d.grabbed && ioctl(d.fd, EVIOCGRAB, 1) == 0) d.grabbed = true;
            else if (!d.grabbed)
                std::fprintf(stderr, "[touch] re-grab failed: %s\n", strerror(errno));
        }
    }
}

void TouchInput::drain() {
    input_event events[64];
    for (Device& d : devices_) {
        while (read(d.fd, events, sizeof(events)) > 0) {}
        d.slots = {};
        d.currentSlot = 0;
    }
    sample_ = Sample{};
}

bool TouchInput::setupUinput(const Device& source) {
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        std::fprintf(stderr, "[uinput] open failed: %s\n", strerror(errno));
        return false;
    }
    auto check = [fd](int rc, const char* what) {
        if (rc < 0) std::fprintf(stderr, "[uinput] %s failed: %s\n", what, strerror(errno));
        return rc >= 0;
    };
    check(ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT), "UI_SET_PROPBIT");
    check(ioctl(fd, UI_SET_EVBIT, EV_ABS), "EV_ABS");
    check(ioctl(fd, UI_SET_EVBIT, EV_SYN), "EV_SYN");
    check(ioctl(fd, UI_SET_EVBIT, EV_KEY), "EV_KEY");
    check(ioctl(fd, UI_SET_ABSBIT, ABS_X), "ABS_X");
    check(ioctl(fd, UI_SET_ABSBIT, ABS_Y), "ABS_Y");
    check(ioctl(fd, UI_SET_ABSBIT, ABS_MT_POSITION_X), "ABS_MT_POSITION_X");
    check(ioctl(fd, UI_SET_ABSBIT, ABS_MT_POSITION_Y), "ABS_MT_POSITION_Y");
    check(ioctl(fd, UI_SET_ABSBIT, ABS_MT_TRACKING_ID), "ABS_MT_TRACKING_ID");
    check(ioctl(fd, UI_SET_KEYBIT, BTN_TOUCH), "BTN_TOUCH");
    check(ioctl(fd, UI_SET_KEYBIT, BTN_TOOL_FINGER), "BTN_TOOL_FINGER");
    uinput_user_dev dev{};
    strncpy(dev.name, "starlight-passthrough", UINPUT_MAX_NAME_SIZE - 1);
    input_id id{};
    if (ioctl(source.fd, EVIOCGID, &id) == 0) dev.id = id;
    dev.absmin[ABS_X] = 0; dev.absmax[ABS_X] = source.maxX;
    dev.absmin[ABS_Y] = 0; dev.absmax[ABS_Y] = source.maxY;
    dev.absmin[ABS_MT_POSITION_X] = 0; dev.absmax[ABS_MT_POSITION_X] = source.maxX;
    dev.absmin[ABS_MT_POSITION_Y] = 0; dev.absmax[ABS_MT_POSITION_Y] = source.maxY;
    dev.absmin[ABS_MT_TRACKING_ID] = 0; dev.absmax[ABS_MT_TRACKING_ID] = 65535;
    if (write(fd, &dev, sizeof(dev)) != static_cast<ssize_t>(sizeof(dev))) {
        std::fprintf(stderr, "[uinput] write device config failed: %s\n", strerror(errno));
        ::close(fd);
        return false;
    }
    if (ioctl(fd, UI_DEV_CREATE) < 0) {
        std::fprintf(stderr, "[uinput] UI_DEV_CREATE failed: %s\n", strerror(errno));
        ::close(fd);
        return false;
    }
    uinputFd_ = fd;
    usleep(150000);
    return true;
}

void TouchInput::setObstacle(float x0, float y0, float x1, float y1) {
    obstacleX0_ = x0; obstacleY0_ = y0; obstacleX1_ = x1; obstacleY1_ = y1;
    hasObstacle_ = true;
}

void TouchInput::mapRaw(const Device& d, float rawX, float rawY, int w, int h, int rotation, float& x, float& y) const {
    const float nx = std::clamp(rawX / static_cast<float>(d.maxX), 0.f, 1.f);
    const float ny = std::clamp(rawY / static_cast<float>(d.maxY), 0.f, 1.f);
    x = nx * w; y = ny * h;
    switch (rotation & 3) {
    case 1: x = ny * w; y = (1.f - nx) * h; break;
    case 2: x = (1.f - nx) * w; y = (1.f - ny) * h; break;
    case 3: x = (1.f - ny) * w; y = nx * h; break;
    default: break;
    }
}

void TouchInput::emitUinput(const input_event* events, size_t count) {
    if (uinputFd_ < 0 || count == 0) return;
    const ssize_t expected = static_cast<ssize_t>(count * sizeof(input_event));
    const ssize_t wrote = write(uinputFd_, events, static_cast<size_t>(expected));
    if (wrote != expected) {
        std::fprintf(stderr, "[uinput] write %zu events returned %zd: %s\n", count, wrote, strerror(errno));
    }
}

void TouchInput::uploadPassThrough() {
    if (uinputFd_ < 0) return;
    bool any = false;
    for (const Device& d : devices_)
        for (const Slot& s : d.slots)
            if (s.pass && s.id >= 0) any = true;
    if (!any && !passActiveLast_) return;

    input_event ev[256]{};
    size_t n = 0;
    if (!passActiveLast_ && any) {
        ev[n++] = input_event{{}, EV_KEY, BTN_TOUCH, 1};
        ev[n++] = input_event{{}, EV_KEY, BTN_TOOL_FINGER, 1};
    }
    if (any) {
        int vid = 1;
        for (const Device& d : devices_) {
            for (const Slot& s : d.slots) {
                if (!s.pass || s.id < 0) { ++vid; continue; }
                const int x = static_cast<int>(std::clamp(s.rawX, 0.f, static_cast<float>(d.maxX)));
                const int y = static_cast<int>(std::clamp(s.rawY, 0.f, static_cast<float>(d.maxY)));
                ev[n++] = input_event{{}, EV_ABS, ABS_X, x};
                ev[n++] = input_event{{}, EV_ABS, ABS_Y, y};
                ev[n++] = input_event{{}, EV_ABS, ABS_MT_POSITION_X, x};
                ev[n++] = input_event{{}, EV_ABS, ABS_MT_POSITION_Y, y};
                ev[n++] = input_event{{}, EV_ABS, ABS_MT_TRACKING_ID, vid};
                ev[n++] = input_event{{}, EV_SYN, SYN_MT_REPORT, 0};
                ++vid;
            }
        }
    } else {
        ev[n++] = input_event{{}, EV_SYN, SYN_MT_REPORT, 0};
    }
    if (!any && passActiveLast_) {
        ev[n++] = input_event{{}, EV_KEY, BTN_TOUCH, 0};
        ev[n++] = input_event{{}, EV_KEY, BTN_TOOL_FINGER, 0};
    }
    ev[n++] = input_event{{}, EV_SYN, SYN_REPORT, 0};
    emitUinput(ev, n);
    passActiveLast_ = any;
}

void TouchInput::poll(int surfaceWidth, int surfaceHeight, int rotation) {
    for (Device& d : devices_) {
        input_event events[64];
        for (;;) {
            ssize_t got = read(d.fd, events, sizeof(events));
            if (got <= 0) break;
            const size_t count = static_cast<size_t>(got) / sizeof(input_event);
            for (size_t i = 0; i < count; ++i) {
                handleEvent(d, events[i]);
                if (events[i].type == EV_SYN && events[i].code == SYN_REPORT)
                    finishFrame(surfaceWidth, surfaceHeight, rotation);
            }
        }
    }
}

void TouchInput::handleEvent(Device& d, const input_event& ev) {
    if (ev.type != EV_ABS) return;
    int slot = d.currentSlot;
    if (slot < 0 || slot >= static_cast<int>(d.slots.size())) return;
    if (ev.code == ABS_MT_SLOT) {
        d.currentSlot = ev.value;
        return;
    }
    switch (ev.code) {
    case ABS_MT_TRACKING_ID:
        if (ev.value < 0) { d.slots[slot] = Slot{}; }
        else d.slots[slot].id = ev.value;
        break;
    case ABS_MT_POSITION_X: d.slots[slot].rawX = static_cast<float>(ev.value); break;
    case ABS_MT_POSITION_Y: d.slots[slot].rawY = static_cast<float>(ev.value); break;
    default: break;
    }
}

void TouchInput::finishFrame(int w, int h, int rotation) {
    if (w <= 0 || h <= 0) return;
    sample_.down = false;
    for (Device& d : devices_) {
        for (Slot& s : d.slots) {
            if (s.id < 0) continue;
            float x = 0, y = 0;
            mapRaw(d, s.rawX, s.rawY, w, h, rotation, x, y);
            if (!s.wasDown) {
                const bool inside = hasObstacle_ && x >= obstacleX0_ && x <= obstacleX1_ &&
                                    y >= obstacleY0_ && y <= obstacleY1_;
                s.pass = !inside;
                s.wasDown = true;
                std::fprintf(stderr, "[touch] down x=%.1f y=%.1f %s\n", x, y, s.pass ? "PASS" : "UI");
                std::fflush(stderr);
            }
            if (!s.pass) {
                sample_.down = true;
                sample_.x = x;
                sample_.y = y;
            }
        }
    }
    uploadPassThrough();
}

void TouchInput::close() {
    if (uinputFd_ >= 0 && passActiveLast_) {
        input_event release[] = {
            input_event{{}, EV_SYN, SYN_MT_REPORT, 0},
            input_event{{}, EV_KEY, BTN_TOUCH, 0},
            input_event{{}, EV_KEY, BTN_TOOL_FINGER, 0},
            input_event{{}, EV_SYN, SYN_REPORT, 0},
        };
        emitUinput(release, sizeof(release) / sizeof(release[0]));
        passActiveLast_ = false;
    }
    if (uinputFd_ >= 0) {
        ioctl(uinputFd_, UI_DEV_DESTROY);
        ::close(uinputFd_);
        uinputFd_ = -1;
    }
    for (Device& d : devices_) {
        if (d.fd >= 0) {
            if (d.grabbed) ioctl(d.fd, EVIOCGRAB, 0);
            ::close(d.fd);
        }
    }
    devices_.clear();
    sample_ = Sample{};
}

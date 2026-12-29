#pragma once

#include <linux/input.h>
#include <array>
#include <string>
#include <vector>

// Reads the physical touch panel directly (root). Touches that start inside the
// floating UI are consumed by ImGui; touches that start outside are re-injected
// through a virtual uinput touchscreen so the app behind stays usable.
class TouchInput {
public:
    struct Sample { bool down = false; float x = 0, y = 0; };
    bool init();
    void close();
    // Release/re-acquire the EVIOCGRAB on the touch panel. Releasing lets the
    // system receive touches directly (used while the panel is hidden).
    void setGrabbed(bool grabbed);
    // Discard queued events and reset slot state (after being hidden).
    void drain();
    void setObstacle(float x0, float y0, float x1, float y1);
    void poll(int surfaceWidth, int surfaceHeight, int rotation);
    const Sample& sample() const { return sample_; }
    const std::string& summary() const { return summary_; }
    bool passThroughReady() const { return uinputFd_ >= 0; }
private:
    struct Slot {
        int id = -1;
        float rawX = 0, rawY = 0;
        bool wasDown = false;
        bool pass = false;
    };
    struct Device {
        int fd = -1;
        int maxX = 1, maxY = 1;
        bool grabbed = false;
        int currentSlot = 0;
        std::array<Slot, 10> slots{};
    };
    std::vector<Device> devices_;
    Sample sample_;
    std::string summary_ = "no touch panel";
    float obstacleX0_ = 0, obstacleY0_ = 0, obstacleX1_ = 0, obstacleY1_ = 0;
    bool hasObstacle_ = false;
    int uinputFd_ = -1;
    bool passActiveLast_ = false;
    bool grabWanted_ = false;  // only grab when uinput passthrough works
    bool setupUinput(const Device& source);
    void uploadPassThrough();
    void emitUinput(const input_event* events, size_t count);
    void mapRaw(const Device& d, float rawX, float rawY, int w, int h, int rotation, float& x, float& y) const;
    void handleEvent(Device& d, const input_event& ev);
    void finishFrame(int w, int h, int rotation);
};

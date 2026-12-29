#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct AMediaCodec;
struct AMediaMuxer;

// Panel self-recording: encodes the panel's own rendered frames (read back
// from its GL framebuffer) to an H.264 MP4 via AMediaCodec + AMediaMuxer.
// This only captures what the panel itself drew; it does not capture the
// screen or any other app.
class Recorder {
public:
    ~Recorder();
    // cropW/cropH are the panel pixel size; output is capped at 1920 wide.
    bool start(int cropW, int cropH, std::string& err);
    // rgba: cropW*cropH*4 bytes, GL bottom-up row order. Copies the frame
    // and queues it for the encoder thread; drops frames if it falls behind.
    void submit(const uint8_t* rgba, int cropW, int cropH);
    // Finishes the file; returns its path (empty on failure).
    std::string stop();
    bool active() const { return active_.load(); }
    float seconds() const { return framesEncoded_.load() / 30.f; }
    int outWidth() const { return outW_; }
    int outHeight() const { return outH_; }

private:
    struct Frame { std::vector<uint8_t> rgba; int w, h; };
    void worker();
    void drainOutput(bool endOfStream);
    void teardown();

    AMediaCodec* codec_ = nullptr;
    AMediaMuxer* muxer_ = nullptr;
    int muxerFd_ = -1;
    int track_ = -1;
    bool muxerStarted_ = false;
    int outW_ = 0, outH_ = 0;
    std::string path_;
    std::atomic<bool> active_{false};
    std::atomic<int> framesEncoded_{0};
    int64_t frameIndex_ = 0;  // worker thread only

    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Frame> queue_;
    bool stopRequested_ = false;
};

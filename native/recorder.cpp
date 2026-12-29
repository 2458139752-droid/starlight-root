#include "recorder.h"

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <media/NdkMediaMuxer.h>
#include <android/log.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
constexpr const char* kTag = "StarlightRecord";
constexpr int kFps = 30;
constexpr int kColorFormatYUV420SemiPlanar = 21;  // COLOR_FormatYUV420SemiPlanar

// RGBA (GL bottom-up) -> NV12, compositing alpha over a dark background so
// the transparent area around the panel does not turn into garbage colours.
void rgbaToNv12(const uint8_t* rgba, int srcW, int srcH,
                uint8_t* nv12, int dstW, int dstH) {
    uint8_t* yPlane = nv12;
    uint8_t* uvPlane = nv12 + dstW * dstH;
    for (int y = 0; y < dstH; ++y) {
        const int sy = srcH - 1 - (y * srcH / dstH);  // flip: GL origin is bottom-left
        const uint8_t* row = rgba + static_cast<size_t>(sy) * srcW * 4;
        for (int x = 0; x < dstW; ++x) {
            const int sx = x * srcW / dstW;
            const uint8_t* px = row + static_cast<size_t>(sx) * 4;
            const int a = px[3];
            const int r = (px[0] * a + 8 * (255 - a)) / 255;
            const int g = (px[1] * a + 12 * (255 - a)) / 255;
            const int b = (px[2] * a + 24 * (255 - a)) / 255;
            // BT.601 limited range
            const int yy = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
            yPlane[y * dstW + x] = static_cast<uint8_t>(std::clamp(yy, 0, 255));
            if ((x & 1) == 0 && (y & 1) == 0) {
                const int u = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
                const int v = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
                uint8_t* uv = uvPlane + (y / 2) * dstW + x;
                uv[0] = static_cast<uint8_t>(std::clamp(u, 0, 255));
                uv[1] = static_cast<uint8_t>(std::clamp(v, 0, 255));
            }
        }
    }
}
}  // namespace

Recorder::~Recorder() {
    if (active_.load()) stop();
}

bool Recorder::start(int cropW, int cropH, std::string& err) {
    if (active_.load()) return true;
    outW_ = std::min(cropW, 1920);
    outH_ = cropH * outW_ / std::max(1, cropW);
    if (outH_ > 1920) { outH_ = 1920; outW_ = cropW * outH_ / std::max(1, cropH); }
    outW_ &= ~1;
    outH_ &= ~1;
    if (outW_ < 64 || outH_ < 64) { err = "panel too small"; return false; }

    mkdir("/sdcard/Download", 0775);
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", std::localtime(&now));
    path_ = std::string("/sdcard/Download/Starlight录制-") + stamp + ".mp4";
    muxerFd_ = open(path_.c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (muxerFd_ < 0) { err = std::string("open failed: ") + strerror(errno); return false; }

    codec_ = AMediaCodec_createEncoderByType("video/avc");
    if (!codec_) { err = "no avc encoder"; teardown(); return false; }
    AMediaFormat* fmt = AMediaFormat_new();
    AMediaFormat_setString(fmt, AMEDIAFORMAT_KEY_MIME, "video/avc");
    AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_WIDTH, outW_);
    AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_HEIGHT, outH_);
    AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_COLOR_FORMAT, kColorFormatYUV420SemiPlanar);
    const int bitrate = std::clamp(outW_ * outH_ * kFps / 8, 4000000, 16000000);
    AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_BIT_RATE, bitrate);
    AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_FRAME_RATE, kFps);
    AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_I_FRAME_INTERVAL, 2);
    media_status_t st = AMediaCodec_configure(codec_, fmt, nullptr, nullptr,
                                              AMEDIACODEC_CONFIGURE_FLAG_ENCODE);
    AMediaFormat_delete(fmt);
    if (st != AMEDIA_OK) { err = "codec configure failed"; teardown(); return false; }
    if (AMediaCodec_start(codec_) != AMEDIA_OK) { err = "codec start failed"; teardown(); return false; }

    muxer_ = AMediaMuxer_new(muxerFd_, AMEDIAMUXER_OUTPUT_FORMAT_MPEG_4);
    if (!muxer_) { err = "muxer create failed"; teardown(); return false; }
    track_ = -1;
    muxerStarted_ = false;
    frameIndex_ = 0;
    framesEncoded_ = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.clear();
        stopRequested_ = false;
    }
    active_ = true;
    thread_ = std::thread(&Recorder::worker, this);
    __android_log_print(ANDROID_LOG_INFO, kTag, "recording %dx%d -> %s", outW_, outH_, path_.c_str());
    std::fprintf(stderr, "[record] start %dx%d %s\n", outW_, outH_, path_.c_str());
    return true;
}

void Recorder::submit(const uint8_t* rgba, int cropW, int cropH) {
    if (!active_.load() || !rgba) return;
    Frame frame;
    frame.w = cropW;
    frame.h = cropH;
    frame.rgba.assign(rgba, rgba + static_cast<size_t>(cropW) * cropH * 4);
    std::lock_guard<std::mutex> lock(mutex_);
    if (queue_.size() >= 3) queue_.pop_front();  // drop oldest, stay realtime
    queue_.push_back(std::move(frame));
    cv_.notify_one();
}

std::string Recorder::stop() {
    if (!active_.load()) return "";
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopRequested_ = true;
    }
    cv_.notify_one();
    if (thread_.joinable()) thread_.join();
    active_ = false;
    const std::string done = path_;
    teardown();
    chmod(done.c_str(), 0644);
    __android_log_print(ANDROID_LOG_INFO, kTag, "saved %s frames=%d", done.c_str(), framesEncoded_.load());
    std::fprintf(stderr, "[record] saved %s frames=%d\n", done.c_str(), framesEncoded_.load());
    return done;
}

void Recorder::teardown() {
    if (muxer_) {
        if (muxerStarted_) AMediaMuxer_stop(muxer_);
        AMediaMuxer_delete(muxer_);
        muxer_ = nullptr;
    }
    muxerStarted_ = false;
    if (codec_) {
        AMediaCodec_stop(codec_);
        AMediaCodec_delete(codec_);
        codec_ = nullptr;
    }
    if (muxerFd_ >= 0) { close(muxerFd_); muxerFd_ = -1; }
}

void Recorder::drainOutput(bool endOfStream) {
    AMediaCodecBufferInfo info{};
    for (;;) {
        const ssize_t idx = AMediaCodec_dequeueOutputBuffer(codec_, &info, endOfStream ? 10000 : 0);
        if (idx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
            if (!muxerStarted_) {
                AMediaFormat* outFmt = AMediaCodec_getOutputFormat(codec_);
                track_ = AMediaMuxer_addTrack(muxer_, outFmt);
                AMediaFormat_delete(outFmt);
                if (track_ >= 0 && AMediaMuxer_start(muxer_) == AMEDIA_OK) muxerStarted_ = true;
            }
            continue;
        }
        if (idx < 0) break;  // try again later / buffers changed
        if (info.size > 0 && muxerStarted_ &&
            !(info.flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG)) {
            uint8_t* buf = AMediaCodec_getOutputBuffer(codec_, idx, nullptr);
            if (buf) AMediaMuxer_writeSampleData(muxer_, track_, buf + info.offset, &info);
        }
        const bool eos = (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0;
        AMediaCodec_releaseOutputBuffer(codec_, idx, false);
        if (eos) break;
    }
}

void Recorder::worker() {
    std::vector<uint8_t> nv12(static_cast<size_t>(outW_) * outH_ * 3 / 2);
    for (;;) {
        Frame frame;
        bool stopping = false;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [&] { return stopRequested_ || !queue_.empty(); });
            if (!queue_.empty()) {
                frame = std::move(queue_.front());
                queue_.pop_front();
            }
            stopping = stopRequested_ && queue_.empty();
        }
        if (!frame.rgba.empty()) {
            rgbaToNv12(frame.rgba.data(), frame.w, frame.h, nv12.data(), outW_, outH_);
            const ssize_t idx = AMediaCodec_dequeueInputBuffer(codec_, 100000);
            if (idx >= 0) {
                size_t cap = 0;
                uint8_t* buf = AMediaCodec_getInputBuffer(codec_, idx, &cap);
                const size_t need = nv12.size();
                if (buf && cap >= need) {
                    std::memcpy(buf, nv12.data(), need);
                    const int64_t pts = frameIndex_ * 1000000 / kFps;
                    AMediaCodec_queueInputBuffer(codec_, idx, 0, need, pts, 0);
                    ++frameIndex_;
                    framesEncoded_ = static_cast<int>(frameIndex_);
                } else {
                    AMediaCodec_queueInputBuffer(codec_, idx, 0, 0,
                                                 frameIndex_ * 1000000 / kFps, 0);
                }
            }
            drainOutput(false);
        }
        if (stopping) break;
    }
    // End of stream: flush encoder and muxer so the MP4 is playable.
    const ssize_t idx = AMediaCodec_dequeueInputBuffer(codec_, 100000);
    if (idx >= 0)
        AMediaCodec_queueInputBuffer(codec_, idx, 0, 0,
                                     frameIndex_ * 1000000 / kFps,
                                     AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
    drainOutput(true);
}

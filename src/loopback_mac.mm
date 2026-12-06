// Loopback on macOS (A1 137): ScreenCaptureKit's audio, what the Mac plays
// (this app's own sound left out), written as a 32-bit float WAV.
// ScreenCaptureKit captures audio from macOS 13; the screen recording
// permission the recorder already asks for covers it.

#include "loopback.h"

#include <QFile>

#import <CoreMedia/CoreMedia.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <algorithm>
#include <cstdio>
#include <vector>

namespace {
constexpr int kRate = 48000;
constexpr int kChannels = 2;

void put32(FILE *f, uint32_t v) { fwrite(&v, 4, 1, f); }
void put16(FILE *f, uint16_t v) { fwrite(&v, 2, 1, f); }
}

API_AVAILABLE(macos(13.0))
@interface A1LoopbackOutput : NSObject <SCStreamOutput>
@property(nonatomic) FILE *file;
@property(nonatomic) int64_t written;     // frames
@property(nonatomic) CMTime start;        // the first buffer's time
@property(nonatomic) BOOL started;
@property(nonatomic) std::atomic<qint64> *frames;
@end

@implementation A1LoopbackOutput

- (void)writeSilence:(int64_t)count
{
    std::vector<float> zeros(size_t(std::min<int64_t>(count, kRate)) * kChannels, 0.0f);
    while (count > 0) {
        const int64_t n = std::min<int64_t>(count, kRate);
        fwrite(zeros.data(), sizeof(float) * kChannels, size_t(n), self.file);
        count -= n;
        self.written += n;
    }
}

- (void)stream:(SCStream *)stream didOutputSampleBuffer:(CMSampleBufferRef)buffer ofType:(SCStreamOutputType)type
{
    if (type != SCStreamOutputTypeAudio || !self.file || !CMSampleBufferIsValid(buffer))
        return;
    CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(buffer);
    const AudioStreamBasicDescription *asbd = format ? CMAudioFormatDescriptionGetStreamBasicDescription(format) : nullptr;
    if (!asbd || asbd->mFormatID != kAudioFormatLinearPCM || !(asbd->mFormatFlags & kAudioFormatFlagIsFloat)
        || asbd->mBitsPerChannel != 32)
        return;
    // Where this buffer belongs on the take's clock: a gap before it (no
    // sound for a while) becomes silence, so the file keeps time.
    const CMTime pts = CMSampleBufferGetPresentationTimeStamp(buffer);
    if (!self.started) {
        self.start = pts;
        self.started = YES;
    }
    const int64_t at = int64_t(CMTimeGetSeconds(CMTimeSubtract(pts, self.start)) * kRate + 0.5);
    if (at > self.written + kRate / 100)
        [self writeSilence:at - self.written];

    size_t needed = 0;
    CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(buffer, &needed, nullptr, 0, nullptr, nullptr, 0, nullptr);
    std::vector<char> storage(needed);
    AudioBufferList *list = reinterpret_cast<AudioBufferList *>(storage.data());
    CMBlockBufferRef block = nullptr;
    if (CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(buffer, nullptr, list, needed, nullptr, nullptr,
                                                                kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment,
                                                                &block) != noErr)
        return;
    const CMItemCount count = CMSampleBufferGetNumSamples(buffer);
    const bool planar = asbd->mFormatFlags & kAudioFormatFlagIsNonInterleaved;
    const int channels = int(asbd->mChannelsPerFrame);
    std::vector<float> out(size_t(count) * kChannels);
    for (CMItemCount i = 0; i < count; ++i)
        for (int c = 0; c < kChannels; ++c) {
            const int from = std::min(c, channels - 1); // mono to both sides
            float v = 0;
            if (planar && UInt32(from) < list->mNumberBuffers)
                v = static_cast<const float *>(list->mBuffers[from].mData)[i];
            else if (!planar && list->mNumberBuffers > 0)
                v = static_cast<const float *>(list->mBuffers[0].mData)[i * channels + from];
            out[size_t(i) * kChannels + c] = v;
        }
    fwrite(out.data(), sizeof(float) * kChannels, size_t(count), self.file);
    self.written += count;
    if (self.frames)
        self.frames->store(self.written);
    CFRelease(block);
}

@end

namespace {
struct MacCapture {
    SCStream *stream = nil;
    id output = nil; // A1LoopbackOutput
    dispatch_queue_t queue = nullptr;
    FILE *file = nullptr;
    long dataSizeAt = 0;
    CFAbsoluteTime begun = 0;
};
}

Loopback::Loopback() = default;

Loopback::~Loopback() { stop(); }

bool Loopback::available()
{
    if (@available(macOS 13.0, *))
        return true;
    return false;
}

bool Loopback::running() const { return m_mac != nullptr; }

bool Loopback::start(const QString &wavPath)
{
    stop();
    m_ok = false;
    m_frames = 0;
    if (@available(macOS 13.0, *)) {
        // The display to attach the audio to (ScreenCaptureKit captures
        // audio alongside a screen); asking waits for the answer.
        __block SCShareableContent *content = nil;
        dispatch_semaphore_t asked = dispatch_semaphore_create(0);
        [SCShareableContent getShareableContentWithCompletionHandler:^(SCShareableContent *c, NSError *) {
            content = c;
            dispatch_semaphore_signal(asked);
        }];
        if (dispatch_semaphore_wait(asked, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC)) != 0 || !content
            || content.displays.count == 0)
            return false;

        SCContentFilter *filter = [[SCContentFilter alloc] initWithDisplay:content.displays.firstObject excludingWindows:@[]];
        SCStreamConfiguration *config = [[SCStreamConfiguration alloc] init];
        config.capturesAudio = YES;
        config.excludesCurrentProcessAudio = YES;
        config.sampleRate = kRate;
        config.channelCount = kChannels;
        // The video it must also make, as small and rare as it goes.
        config.width = 2;
        config.height = 2;
        config.minimumFrameInterval = CMTimeMake(1, 1);

        FILE *file = fopen(wavPath.toUtf8().constData(), "wb");
        if (!file)
            return false;
        // 32-bit float PCM (format 3); sizes filled in at the end.
        fwrite("RIFF", 1, 4, file);
        put32(file, 0);
        fwrite("WAVEfmt ", 1, 8, file);
        put32(file, 16);
        put16(file, 3);
        put16(file, kChannels);
        put32(file, kRate);
        put32(file, kRate * kChannels * 4);
        put16(file, kChannels * 4);
        put16(file, 32);
        fwrite("data", 1, 4, file);
        const long dataSizeAt = ftell(file);
        put32(file, 0);

        A1LoopbackOutput *output = [[A1LoopbackOutput alloc] init];
        output.file = file;
        output.frames = &m_frames;
        dispatch_queue_t queue = dispatch_queue_create("a1edit.loopback", DISPATCH_QUEUE_SERIAL);
        SCStream *stream = [[SCStream alloc] initWithFilter:filter configuration:config delegate:nil];
        NSError *error = nil;
        if (![stream addStreamOutput:output type:SCStreamOutputTypeAudio sampleHandlerQueue:queue error:&error]) {
            fclose(file);
            QFile::remove(wavPath);
            return false;
        }
        __block BOOL began = NO;
        dispatch_semaphore_t ready = dispatch_semaphore_create(0);
        [stream startCaptureWithCompletionHandler:^(NSError *e) {
            began = e == nil;
            dispatch_semaphore_signal(ready);
        }];
        if (dispatch_semaphore_wait(ready, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC)) != 0 || !began) {
            dispatch_sync(queue, ^{ output.file = nullptr; });
            fclose(file);
            QFile::remove(wavPath);
            return false;
        }
        auto *capture = new MacCapture;
        capture->stream = stream;
        capture->output = output;
        capture->queue = queue;
        capture->file = file;
        capture->dataSizeAt = dataSizeAt;
        capture->begun = CFAbsoluteTimeGetCurrent();
        m_mac = capture;
        m_ok = true;
        return true;
    }
    Q_UNUSED(wavPath);
    return false;
}

void Loopback::stop()
{
    auto *capture = static_cast<MacCapture *>(m_mac);
    if (!capture)
        return;
    m_mac = nullptr;
    if (@available(macOS 13.0, *)) {
        dispatch_semaphore_t stopped = dispatch_semaphore_create(0);
        [capture->stream stopCaptureWithCompletionHandler:^(NSError *) { dispatch_semaphore_signal(stopped); }];
        dispatch_semaphore_wait(stopped, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC));
        A1LoopbackOutput *output = capture->output;
        const double ran = CFAbsoluteTimeGetCurrent() - capture->begun;
        dispatch_sync(capture->queue, ^{
            // Silence to the end if nothing came in at the last.
            const int64_t due = int64_t(ran * kRate);
            if (due > output.written + kRate / 10)
                [output writeSilence:due - output.written];
            output.file = nullptr;
        });
        m_frames = output.written;
    }
    FILE *file = capture->file;
    const long end = ftell(file);
    fseek(file, 4, SEEK_SET);
    put32(file, uint32_t(end - 8));
    fseek(file, capture->dataSizeAt, SEEK_SET);
    put32(file, uint32_t(end - capture->dataSizeAt - 4));
    fclose(file);
    delete capture;
}

void Loopback::run(QString) {}

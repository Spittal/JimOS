/* jimos-watch's sound on macOS (issue #107, E453): the HAL's audio units, for the least delay. Through SDL (its
 * AudioQueue), the unit's USB sound came in bursts two device buffers long (1,024 frames, 23 ms), whatever block was
 * asked, and had to be held that far behind. Here the output and the recording device each run in blocks of about
 * 256 frames: this process's own IO buffer size (kAudioDevicePropertyBufferFrameSize, within the device's range; other
 * processes keep theirs), an AUHAL unit on the recording device (input only) and the default output unit. Elsewhere
 * SDL's sound, as before. */
#include "watch_macos.h"

#ifdef __APPLE__
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <stdio.h>
#include <string.h>

#define RATE 44100.0
#define MOST_FRAMES 4096u

static AudioUnit out_unit, in_unit;
static watch_sound_fn play_fn, heard_fn;
static uint8_t in_pcm[MOST_FRAMES * 4];

static int name_of(AudioObjectID device, char *text, size_t size)
{
    AudioObjectPropertyAddress at = { kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal,
                                      kAudioObjectPropertyElementMain };
    CFStringRef name = NULL;
    UInt32 n = sizeof name;
    if (AudioObjectGetPropertyData(device, &at, 0, NULL, &n, &name) != noErr || !name) {
        return 0;
    }
    const int ok = CFStringGetCString(name, text, (CFIndex)size, kCFStringEncodingUTF8);
    CFRelease(name);
    return ok;
}

static int has_input(AudioObjectID device)
{
    AudioObjectPropertyAddress at = { kAudioDevicePropertyStreams, kAudioObjectPropertyScopeInput,
                                      kAudioObjectPropertyElementMain };
    UInt32 size = 0;
    return AudioObjectGetPropertyDataSize(device, &at, 0, NULL, &size) == noErr && size > 0;
}

static void set_frames(AudioObjectID device, uint32_t frames)
{
    AudioObjectPropertyAddress range_at = { kAudioDevicePropertyBufferFrameSizeRange, kAudioObjectPropertyScopeGlobal,
                                            kAudioObjectPropertyElementMain };
    AudioValueRange range;
    UInt32 size = sizeof range;
    if (AudioObjectGetPropertyData(device, &range_at, 0, NULL, &size, &range) == noErr && frames < range.mMinimum) {
        frames = (uint32_t)range.mMinimum;
    }
    AudioObjectPropertyAddress at = { kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal,
                                      kAudioObjectPropertyElementMain };
    UInt32 value = frames;
    AudioObjectSetPropertyData(device, &at, 0, NULL, sizeof value, &value);
}

static const AudioStreamBasicDescription PCM = {
    .mSampleRate = RATE, .mFormatID = kAudioFormatLinearPCM,
    .mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked,
    .mBytesPerPacket = 4, .mFramesPerPacket = 1, .mBytesPerFrame = 4, .mChannelsPerFrame = 2, .mBitsPerChannel = 16,
};

static OSStatus render(void *unused, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *at, UInt32 bus,
                       UInt32 frames, AudioBufferList *data)
{
    (void)unused, (void)flags, (void)at, (void)bus, (void)frames;
    play_fn(NULL, data->mBuffers[0].mData, (int)data->mBuffers[0].mDataByteSize);
    return noErr;
}

static OSStatus captured(void *unused, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *at, UInt32 bus,
                         UInt32 frames, AudioBufferList *data)
{
    (void)unused, (void)data;
    if (frames > MOST_FRAMES) {
        return noErr;
    }
    AudioBufferList list = { 1, { { 2, frames * 4u, in_pcm } } };
    if (AudioUnitRender(in_unit, flags, at, bus, frames, &list) == noErr) {
        heard_fn(NULL, in_pcm, (int)(frames * 4u));
    }
    return noErr;
}

static AudioUnit unit_of(OSType subtype)
{
    const AudioComponentDescription d = { kAudioUnitType_Output, subtype, kAudioUnitManufacturer_Apple, 0, 0 };
    AudioComponent c = AudioComponentFindNext(NULL, &d);
    AudioUnit u = NULL;
    return c && AudioComponentInstanceNew(c, &u) == noErr ? u : NULL;
}

static AudioObjectID default_output(void)
{
    AudioObjectPropertyAddress at = { kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal,
                                      kAudioObjectPropertyElementMain };
    AudioObjectID out = kAudioObjectUnknown;
    UInt32 size = sizeof out;
    AudioObjectGetPropertyData(kAudioObjectSystemObject, &at, 0, NULL, &size, &out);
    return out;
}

static int open_output(watch_sound_fn play, uint32_t frames)
{
    const AudioObjectID device = default_output();
    out_unit = unit_of(kAudioUnitSubType_DefaultOutput);
    if (device == kAudioObjectUnknown || !out_unit) {
        return 0;
    }
    set_frames(device, frames);
    play_fn = play;
    const AURenderCallbackStruct cb = { render, NULL };
    if (AudioUnitSetProperty(out_unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &PCM,
                             sizeof PCM) != noErr ||
        AudioUnitSetProperty(out_unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb,
                             sizeof cb) != noErr ||
        AudioUnitInitialize(out_unit) != noErr || AudioOutputUnitStart(out_unit) != noErr) {
        AudioComponentInstanceDispose(out_unit);
        out_unit = NULL;
        return 0;
    }
    return 1;
}

static int open_input(AudioObjectID device, watch_sound_fn heard, uint32_t frames)
{
    in_unit = unit_of(kAudioUnitSubType_HALOutput);
    if (!in_unit) {
        return 0;
    }
    set_frames(device, frames);
    heard_fn = heard;
    const UInt32 on = 1, off = 0;
    const AURenderCallbackStruct cb = { captured, NULL };
    if (AudioUnitSetProperty(in_unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &on,
                             sizeof on) != noErr ||
        AudioUnitSetProperty(in_unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &off,
                             sizeof off) != noErr ||
        AudioUnitSetProperty(in_unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &device,
                             sizeof device) != noErr ||
        AudioUnitSetProperty(in_unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 1, &PCM,
                             sizeof PCM) != noErr ||
        AudioUnitSetProperty(in_unit, kAudioOutputUnitProperty_SetInputCallback, kAudioUnitScope_Global, 0, &cb,
                             sizeof cb) != noErr ||
        AudioUnitInitialize(in_unit) != noErr || AudioOutputUnitStart(in_unit) != noErr) {
        AudioComponentInstanceDispose(in_unit);
        in_unit = NULL;
        return 0;
    }
    return 1;
}

int watch_native_sound(watch_sound_fn play, const char *named, watch_sound_fn heard, uint32_t frames, int *out, int *in)
{
    *out = *in = 0;
    AudioObjectID found = kAudioObjectUnknown;
    char text[256];
    if (named) {
        AudioObjectPropertyAddress all = { kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                           kAudioObjectPropertyElementMain };
        AudioObjectID devices[128];
        UInt32 size = sizeof devices;
        if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &all, 0, NULL, &size, devices) == noErr) {
            for (UInt32 i = 0; i < size / sizeof devices[0] && found == kAudioObjectUnknown; i++) {
                if (has_input(devices[i]) && name_of(devices[i], text, sizeof text) && strstr(text, named)) {
                    found = devices[i];
                }
            }
        }
        if (found == kAudioObjectUnknown) {
            fprintf(stderr, "jimos-watch: no recording device named like %s: no sound\n", named);
        }
        if (play && name_of(default_output(), text, sizeof text) && strstr(text, named)) {
            fprintf(stderr, "jimos-watch: this computer's output is the unit itself: none played (it would go round)\n");
            play = NULL;
        }
    }
    if (play) {
        *out = open_output(play, frames);
        if (!*out) {
            fprintf(stderr, "jimos-watch: no sound output\n");
        }
    }
    if (found != kAudioObjectUnknown) {
        *in = open_input(found, heard, frames);
        name_of(found, text, sizeof text);
        if (*in) {
            fprintf(stderr, "jimos-watch: sound from %s\n", text);
        } else {
            fprintf(stderr, "jimos-watch: can't open %s: no sound\n", text);
        }
    }
    return 0;
}

void watch_native_stop(void)
{
    if (in_unit) {
        AudioOutputUnitStop(in_unit);
        AudioUnitUninitialize(in_unit);
        AudioComponentInstanceDispose(in_unit);
        in_unit = NULL;
    }
    if (out_unit) {
        AudioOutputUnitStop(out_unit);
        AudioUnitUninitialize(out_unit);
        AudioComponentInstanceDispose(out_unit);
        out_unit = NULL;
    }
}
#else
int watch_native_sound(watch_sound_fn play, const char *named, watch_sound_fn heard, uint32_t frames, int *out, int *in)
{
    (void)play, (void)named, (void)heard, (void)frames;
    *out = *in = 0;
    return -1;
}

void watch_native_stop(void)
{
}
#endif
